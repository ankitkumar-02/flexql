/*
 * query.cpp
 * Executes SQL commands against the in-memory database.
 *
 * Supported:
 *   CREATE TABLE ... (col TYPE [PRIMARY KEY] [NOT NULL], ...)
 *   INSERT INTO table VALUES (...) [EXPIRY <seconds>]
 *   SELECT * FROM table [WHERE col op value]
 *   SELECT col1, col2 FROM table [WHERE col op value]
 *   SELECT * FROM tableA INNER JOIN tableB ON colA = colB [WHERE ...]
 *
 * Design notes:
 *   - Storage: row-major (vector of Row per table)
 *   - Indexing: hash map on primary key column (O(1) lookup)
 *   - INNER JOIN uses a nested-loop cross-product algorithm and then
 *     applies the ON predicate to keep only matching row pairs
 *   - Cache is populated after every SELECT but results are always
 *     computed fresh from the database for consistency
 *   - INT type is accepted in SQL but stored as DECIMAL internally
 *   - DATETIME type is not supported (optional per spec)
 */

#include "../../include/query/query.h"
#include "../../include/storage/storage.h"
#include "../../include/parser/parser.h"
#include "../../include/utils/utils.h"
#include "../../include/index/index.h"
#include "../../include/cache/cache.h"
#include "../../include/expiration/expiration.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <limits>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

struct JoinedSelectColumn {
    bool        from_left = true;
    int         index     = -1;
    std::string name;
};

struct JoinConditionPlan {
    bool               active = false;
    JoinedSelectColumn left;
    std::string        op;
    JoinedSelectColumn right;
};

struct JoinWherePlan {
    bool               active = false;
    JoinedSelectColumn lhs;
    std::string        op;
    std::string        rhs;
};

/* ================================================================
   Shared helpers
   ================================================================ */
static std::string normalizeToken(const std::string &token) {
    std::string normalized = toUpper(trim(token));
    if (!normalized.empty() && normalized.back() == ';') normalized.pop_back();
    return trim(normalized);
}

static std::string_view trimView(std::string_view s) {
    while (!s.empty() && std::isspace((unsigned char)s.front())) s.remove_prefix(1);
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.remove_suffix(1);
    return s;
}

static bool equalsAtIgnoreCase(std::string_view text, size_t start, const char *keyword) {
    for (size_t i = 0; keyword[i] != '\0'; i++) {
        if (start + i >= text.size()) return false;
        if (std::toupper((unsigned char)text[start + i]) != keyword[i]) return false;
    }
    return true;
}

static time_t parseExpirySuffixView(std::string_view sql, size_t &content_end) {
    content_end = sql.size();

    size_t tail = sql.find_last_not_of(" \t\r\n;");
    if (tail == std::string_view::npos) return 0;

    if (!std::isdigit((unsigned char)sql[tail])) return 0;

    size_t num_start = tail;
    while (num_start > 0 && std::isdigit((unsigned char)sql[num_start - 1])) {
        num_start--;
    }

    size_t kw_end = (num_start == 0)
                  ? std::string_view::npos
                  : sql.find_last_not_of(" \t\r\n", num_start - 1);
    if (kw_end == std::string_view::npos || kw_end + 1 < 6) return 0;

    size_t expiry_pos = kw_end + 1 - 6;
    if (!equalsAtIgnoreCase(sql, expiry_pos, "EXPIRY")) return 0;
    if (expiry_pos > 0 && !std::isspace((unsigned char)sql[expiry_pos - 1])) return 0;

    long long seconds = 0;
    try {
        seconds = std::stoll(std::string(sql.substr(num_start, tail - num_start + 1)));
    } catch (...) {
        return 0;
    }
    if (seconds <= 0) return 0;

    content_end = expiry_pos;
    while (content_end > 0 && std::isspace((unsigned char)sql[content_end - 1])) {
        content_end--;
    }

    return time(nullptr) + static_cast<time_t>(seconds);
}

static size_t findCaseInsensitive(
    std::string_view text,
    std::string_view pattern,
    size_t start_pos = 0)
{
    if (pattern.empty()) return start_pos <= text.size() ? start_pos : std::string::npos;
    if (start_pos >= text.size()) return std::string::npos;

    auto it = std::search(
        text.begin() + static_cast<std::ptrdiff_t>(start_pos),
        text.end(),
        pattern.begin(),
        pattern.end(),
        [](char a, char b) {
            return std::toupper((unsigned char)a) == std::toupper((unsigned char)b);
        });

    if (it == text.end()) return std::string::npos;
    return static_cast<size_t>(it - text.begin());
}

static bool containsLogicalAndOr(const std::string &expr) {
    bool in_quote = false;
    char quote_char = '\0';
    std::string current_token;

    auto flush_token = [&](bool &found) {
        if (current_token.empty()) return;
        std::string t = toUpper(current_token);
        if (t == "AND" || t == "OR") {
            found = true;
        }
        current_token.clear();
    };

    bool found = false;
    for (char c : expr) {
        if (!in_quote && (c == '\'' || c == '"')) {
            flush_token(found);
            if (found) return true;
            in_quote = true;
            quote_char = c;
            continue;
        }
        if (in_quote && c == quote_char) {
            in_quote = false;
            continue;
        }
        if (in_quote) continue;

        if (std::isalnum((unsigned char)c) || c == '_') {
            current_token.push_back(c);
        } else {
            flush_token(found);
            if (found) return true;
        }
    }
    flush_token(found);
    return found;
}

static size_t nextGrowthCapacity(size_t current_capacity, size_t required_size, size_t min_capacity) {
    size_t cap = current_capacity;
    if (cap < min_capacity) cap = min_capacity;

    while (cap < required_size) {
        if (cap > std::numeric_limits<size_t>::max() / 2) {
            return required_size;
        }
        cap *= 2;
    }
    return cap;
}

static bool validateValueForColumn(
    const ColumnDef &column,
    const std::string &value,
    std::string &error);

static std::string normalizeParsedValue(std::string_view raw) {
    size_t start = 0;
    size_t end = raw.size();

    while (start < end && std::isspace((unsigned char)raw[start])) start++;
    while (end > start && std::isspace((unsigned char)raw[end - 1])) end--;

    raw = raw.substr(start, end - start);
    if (raw.size() >= 2 &&
        ((raw.front() == '\'' && raw.back() == '\'') ||
         (raw.front() == '"' && raw.back() == '"'))) {
        raw = raw.substr(1, raw.size() - 2);
    }
    return std::string(raw);
}

static std::vector<std::string> splitStatements(const std::string &sql) {
    std::vector<std::string> statements;
    std::string current;
    bool in_quote = false;
    char quote_char = '\0';

    for (char c : sql) {
        if (!in_quote && (c == '\'' || c == '"')) {
            in_quote = true;
            quote_char = c;
            current += c;
            continue;
        }

        if (in_quote && c == quote_char) {
            in_quote = false;
            current += c;
            continue;
        }

        if (!in_quote && c == ';') {
            std::string stmt = trim(current);
            if (!stmt.empty()) statements.push_back(stmt);
            current.clear();
            continue;
        }

        current += c;
    }

    std::string tail = trim(current);
    if (!tail.empty()) statements.push_back(tail);
    return statements;
}

static bool countInsertValueTuples(
    std::string_view values_section,
    size_t &tuple_count,
    std::string &error)
{
    tuple_count = 0;

    bool in_quote = false;
    char quote_char = '\0';
    int paren_depth = 0;

    for (char c : values_section) {
        if (!in_quote && (c == '\'' || c == '"')) {
            if (paren_depth == 0) {
                error = "ERROR: Invalid VALUES syntax\n";
                return false;
            }
            in_quote = true;
            quote_char = c;
            continue;
        }

        if (in_quote && c == quote_char) {
            in_quote = false;
            continue;
        }

        if (in_quote) continue;

        if (c == '(') {
            paren_depth++;
            continue;
        }

        if (c == ')') {
            paren_depth--;
            if (paren_depth < 0) {
                error = "ERROR: Invalid VALUES syntax\n";
                return false;
            }
            if (paren_depth == 0) tuple_count++;
            continue;
        }

        if (paren_depth == 0 &&
            !std::isspace((unsigned char)c) &&
            c != ',' &&
            c != ';') {
            error = "ERROR: Invalid VALUES syntax\n";
            return false;
        }
    }

    if (paren_depth != 0 || in_quote || tuple_count == 0) {
        error = "ERROR: Invalid VALUES syntax\n";
        return false;
    }

    return true;
}

static bool parseAndInsertTuples(
    std::string_view values_section,
    Table *tbl,
    time_t expiry,
    size_t &inserted_count,
    std::string &error)
{
    inserted_count = 0;

    bool in_quote = false;
    char quote_char = '\0';
    int paren_depth = 0;
    size_t token_start = std::string_view::npos;

    std::vector<std::string> normalized_values;
    normalized_values.reserve(tbl->columns.size());

    auto push_value = [&](std::string_view raw_value) -> bool {
        int col_idx = static_cast<int>(normalized_values.size());
        if (col_idx >= static_cast<int>(tbl->columns.size())) {
            error = "ERROR: Column count mismatch. Expected " +
                    std::to_string(tbl->columns.size()) + " got " +
                    std::to_string(col_idx + 1) + "\n";
            return false;
        }

        std::string v = normalizeParsedValue(raw_value);
        if (tbl->columns[col_idx].not_null && v.empty()) {
            error = "ERROR: NOT NULL constraint violated for column: " +
                    tbl->columns[col_idx].name + "\n";
            return false;
        }

        std::string type_error;
        if (!validateValueForColumn(tbl->columns[col_idx], v, type_error)) {
            error = type_error;
            return false;
        }

        normalized_values.push_back(std::move(v));
        return true;
    };

    auto finalize_tuple = [&]() -> bool {
        if (normalized_values.size() != tbl->columns.size()) {
            error = "ERROR: Column count mismatch. Expected " +
                    std::to_string(tbl->columns.size()) + " got " +
                    std::to_string(normalized_values.size()) + "\n";
            return false;
        }

        if (tbl->pk_col >= 0) {
            const std::string &pk_value = normalized_values[tbl->pk_col];
            if (pk_value.empty()) {
                error = "ERROR: PRIMARY KEY cannot be empty for column: " +
                        tbl->columns[tbl->pk_col].name + "\n";
                return false;
            }

            int existing = index_lookup(tbl, pk_value);
            if (existing >= 0 && existing < (int)tbl->rows.size() &&
                !isExpired(tbl->rows[existing].expiry)) {
                error = "ERROR: Duplicate PRIMARY KEY value: " + pk_value + "\n";
                return false;
            }
        }

        Row row;
        row.values = std::move(normalized_values);
        row.expiry = expiry;
        tbl->rows.push_back(std::move(row));
        size_t row_pos = tbl->rows.size() - 1;

        if (tbl->pk_col >= 0) {
            index_insert(tbl, tbl->rows[row_pos].values[tbl->pk_col], row_pos);
        }

        inserted_count++;
        normalized_values.clear();
        if (normalized_values.capacity() < tbl->columns.size()) {
            normalized_values.reserve(tbl->columns.size());
        }
        return true;
    };

    for (size_t i = 0; i < values_section.size(); i++) {
        char c = values_section[i];
        if (in_quote) {
            if (c == quote_char) in_quote = false;
            continue;
        }

        if (c == '\'' || c == '"') {
            if (paren_depth == 0) {
                error = "ERROR: Invalid VALUES syntax\n";
                return false;
            }
            in_quote = true;
            quote_char = c;
            continue;
        }

        if (c == '(') {
            if (paren_depth == 0) {
                normalized_values.clear();
                token_start = i + 1;
            }
            paren_depth++;
            continue;
        }

        if (c == ')') {
            paren_depth--;
            if (paren_depth < 0) {
                error = "ERROR: Invalid VALUES syntax\n";
                return false;
            }

            if (paren_depth == 0) {
                if (token_start == std::string_view::npos || token_start > i) {
                    error = "ERROR: Invalid VALUES syntax\n";
                    return false;
                }
                if (!push_value(values_section.substr(token_start, i - token_start))) return false;
                if (!finalize_tuple()) return false;
                token_start = std::string_view::npos;
                continue;
            }
            continue;
        }

        if (paren_depth == 0) {
            if (!std::isspace((unsigned char)c) && c != ',' && c != ';') {
                error = "ERROR: Invalid VALUES syntax\n";
                return false;
            }
            continue;
        }

        if (paren_depth == 1 && c == ',') {
            if (token_start == std::string_view::npos || token_start > i) {
                error = "ERROR: Invalid VALUES syntax\n";
                return false;
            }
            if (!push_value(values_section.substr(token_start, i - token_start))) return false;
            token_start = i + 1;
            continue;
        }
    }

    if (in_quote || paren_depth != 0) {
        error = "ERROR: Invalid VALUES syntax\n";
        return false;
    }

    return inserted_count > 0;
}

static int findColumnIndexByName(const Table *tbl, const std::string &column_name) {
    if (!tbl) return -1;
    for (int i = 0; i < (int)tbl->columns.size(); i++) {
        if (tbl->columns[i].name == column_name) return i;
    }
    return -1;
}

static int findTableColumnIndex(const Table *tbl, const std::string &token) {
    if (!tbl) return -1;

    std::string normalized = normalizeToken(token);
    size_t dot = normalized.find('.');
    if (dot != std::string::npos) {
        if (normalized.substr(0, dot) != tbl->name) return -1;
        normalized = normalized.substr(dot + 1);
    }

    return findColumnIndexByName(tbl, normalized);
}

static bool isDecimalValue(const std::string &value) {
    size_t i = 0;
    const size_t n = value.size();

    while (i < n && std::isspace((unsigned char)value[i])) i++;
    if (i == n) return false;

    if (value[i] == '+' || value[i] == '-') i++;

    bool has_int_digits = false;
    while (i < n && std::isdigit((unsigned char)value[i])) {
        has_int_digits = true;
        i++;
    }

    bool has_frac_digits = false;
    if (i < n && value[i] == '.') {
        i++;
        while (i < n && std::isdigit((unsigned char)value[i])) {
            has_frac_digits = true;
            i++;
        }
    }

    if (!has_int_digits && !has_frac_digits) return false;

    if (i < n && (value[i] == 'e' || value[i] == 'E')) {
        i++;
        if (i < n && (value[i] == '+' || value[i] == '-')) i++;

        bool has_exp_digits = false;
        while (i < n && std::isdigit((unsigned char)value[i])) {
            has_exp_digits = true;
            i++;
        }
        if (!has_exp_digits) return false;
    }

    while (i < n && std::isspace((unsigned char)value[i])) i++;
    return i == n;
}

static bool validateValueForColumn(
    const ColumnDef &column,
    const std::string &value,
    std::string &error)
{
    if (column.type == TYPE_DECIMAL && !isDecimalValue(value)) {
        error = "ERROR: Invalid DECIMAL value for column: " + column.name + "\n";
        return false;
    }
    return true;
}

static bool resolveJoinColumnRef(
    const Table *left_table,
    const Table *right_table,
    const std::string &token,
    JoinedSelectColumn &column,
    std::string &error)
{
    std::string normalized = normalizeToken(token);
    if (normalized.empty()) {
        error = "ERROR: Missing column reference in JOIN query\n";
        return false;
    }

    size_t dot = normalized.find('.');
    if (dot != std::string::npos) {
        std::string table_name  = normalized.substr(0, dot);
        std::string column_name = normalized.substr(dot + 1);

        if (table_name == left_table->name) {
            int idx = findColumnIndexByName(left_table, column_name);
            if (idx < 0) {
                error = "ERROR: Column not found: " + normalized + "\n";
                return false;
            }
            column.from_left = true;
            column.index     = idx;
            column.name      = left_table->name + "." + left_table->columns[idx].name;
            return true;
        }

        if (table_name == right_table->name) {
            int idx = findColumnIndexByName(right_table, column_name);
            if (idx < 0) {
                error = "ERROR: Column not found: " + normalized + "\n";
                return false;
            }
            column.from_left = false;
            column.index     = idx;
            column.name      = right_table->name + "." + right_table->columns[idx].name;
            return true;
        }

        error = "ERROR: Unknown table reference: " + table_name + "\n";
        return false;
    }

    int left_idx  = findColumnIndexByName(left_table, normalized);
    int right_idx = findColumnIndexByName(right_table, normalized);

    if (left_idx >= 0 && right_idx >= 0) {
        error = "ERROR: Ambiguous column reference: " + normalized + "\n";
        return false;
    }

    if (left_idx >= 0) {
        column.from_left = true;
        column.index     = left_idx;
        column.name      = left_table->name + "." + left_table->columns[left_idx].name;
        return true;
    }

    if (right_idx >= 0) {
        column.from_left = false;
        column.index     = right_idx;
        column.name      = right_table->name + "." + right_table->columns[right_idx].name;
        return true;
    }

    error = "ERROR: Column not found: " + normalized + "\n";
    return false;
}

static std::string valueFromJoinedRow(
    const Row &left_row,
    const Row &right_row,
    const JoinedSelectColumn &column)
{
    const Row &source = column.from_left ? left_row : right_row;
    if (column.index < 0 || column.index >= (int)source.values.size()) return "NULL";
    return source.values[column.index];
}

/* ================================================================
   Evaluate a WHERE condition against a single row
   ================================================================ */
static bool evalWhere(const Row &row, const Table *tbl, const WhereClause &wc) {
    if (!wc.active) return true;

    int idx = findTableColumnIndex(tbl, wc.col);
    if (idx < 0 || idx >= (int)row.values.size()) return false;

    return compareValues(row.values[idx], wc.op, unquote(wc.val));
}

static bool parseJoinConditionExpr(
    const Table *left_table,
    const Table *right_table,
    const std::string &expr,
    JoinConditionPlan &plan,
    std::string &error)
{
    WhereClause wc = parseWhereExpr(expr);
    if (!wc.active) {
        error = "ERROR: Invalid ON clause\n";
        return false;
    }
    if (wc.op != "=") {
        error = "ERROR: JOIN only supports equality conditions\n";
        return false;
    }

    if (!resolveJoinColumnRef(left_table, right_table, wc.col, plan.left, error))
        return false;
    if (!resolveJoinColumnRef(left_table, right_table, wc.val, plan.right, error))
        return false;

    plan.active = true;
    plan.op     = wc.op;
    return true;
}

static bool buildJoinWherePlan(
    const Table *left_table,
    const Table *right_table,
    const WhereClause &wc,
    JoinWherePlan &plan,
    std::string &error)
{
    if (!wc.active) return true;

    if (!resolveJoinColumnRef(left_table, right_table, wc.col, plan.lhs, error))
        return false;

    plan.active = true;
    plan.op     = wc.op;
    plan.rhs    = unquote(wc.val);
    return true;
}

static bool evalJoinCondition(
    const Row &left_row,
    const Row &right_row,
    const JoinConditionPlan &plan)
{
    if (!plan.active) return true;
    return compareValues(
        valueFromJoinedRow(left_row, right_row, plan.left),
        plan.op,
        valueFromJoinedRow(left_row, right_row, plan.right));
}

static bool evalJoinWhere(
    const Row &left_row,
    const Row &right_row,
    const JoinWherePlan &plan)
{
    if (!plan.active) return true;
    return compareValues(
        valueFromJoinedRow(left_row, right_row, plan.lhs),
        plan.op,
        plan.rhs);
}

/* ================================================================
   CREATE TABLE
   ================================================================ */
static std::string execCreateTable(const std::string &sql) {
    std::string s  = trim(sql);
    std::string su = toUpper(s);

    size_t pos = su.find("TABLE");
    if (pos == std::string::npos) return "ERROR: Missing TABLE keyword\n";
    pos += 5;
    while (pos < s.size() && s[pos] == ' ') pos++;

    size_t ns = pos;
    while (pos < s.size() && s[pos] != '(' && s[pos] != ' ') pos++;
    std::string tname = toUpper(trim(s.substr(ns, pos - ns)));
    if (tname.empty()) return "ERROR: Missing table name\n";

    size_t open  = s.find('(', pos);
    size_t close = s.rfind(')');
    if (open == std::string::npos || close == std::string::npos || close <= open)
        return "ERROR: Missing parentheses in CREATE TABLE\n";

    std::string col_str = s.substr(open + 1, close - open - 1);
    auto col_defs = splitRespectingQuotes(col_str, ',');

    Table *tbl = new Table();
    tbl->name = tname;

    for (const auto &raw_def : col_defs) {
        std::string def = trim(raw_def);
        if (def.empty()) continue;

        std::istringstream iss(def);
        std::string cname, type_str;
        iss >> cname >> type_str;
        if (cname.empty() || type_str.empty()) {
            delete tbl;
            return "ERROR: Invalid column definition: " + def + "\n";
        }

        cname    = toUpper(cname);
        type_str = toUpper(type_str);

        if (findColumnIndexByName(tbl, cname) >= 0) {
            delete tbl;
            return "ERROR: Duplicate column name: " + cname + "\n";
        }

        size_t pp = type_str.find('(');
        if (pp != std::string::npos) type_str = type_str.substr(0, pp);

        ColumnDef cd;
        cd.name        = cname;
        cd.primary_key = false;
        cd.not_null    = false;

        if (type_str == "INT" || type_str == "INTEGER" ||
            type_str == "DECIMAL" || type_str == "FLOAT" || type_str == "DOUBLE") {
            cd.type = TYPE_DECIMAL;
        } else if (type_str == "VARCHAR" || type_str == "CHAR" || type_str == "TEXT") {
            cd.type = TYPE_VARCHAR;
        } else if (type_str == "DATETIME") {
            delete tbl;
            return "ERROR: DATETIME type is not supported in this implementation\n";
        } else {
            delete tbl;
            return "ERROR: Unsupported column type: " + type_str + "\n";
        }

        std::string rest;
        std::getline(iss, rest);
        std::string rest_u = toUpper(rest);
        if (rest_u.find("PRIMARY KEY") != std::string::npos) {
            if (tbl->pk_col != -1) {
                delete tbl;
                return "ERROR: Only one PRIMARY KEY column is allowed\n";
            }
            cd.primary_key = true;
            cd.not_null    = true;
            tbl->pk_col    = (int)tbl->columns.size();
        }
        if (rest_u.find("NOT NULL") != std::string::npos) cd.not_null = true;

        tbl->columns.push_back(cd);
    }

    if (tbl->columns.empty()) { delete tbl; return "ERROR: No columns defined\n"; }

    std::lock_guard<std::mutex> lock(g_db.tables_mtx);
    if (g_db.tables.count(tname)) {
        delete tbl;
        return "ERROR: Table already exists: " + tname + "\n";
    }
    g_db.tables[tname] = tbl;
    return "OK: Table created: " + tname + "\n";
}

/* ================================================================
   INSERT
   ================================================================ */
static std::string execInsert(const std::string &sql_raw) {
    std::string_view sql_view = trimView(sql_raw);
    if (sql_view.empty()) return "ERROR: Invalid VALUES syntax\n";

    size_t content_end = sql_view.size();
    time_t expiry = parseExpirySuffixView(sql_view, content_end);

    std::string_view s = trimView(sql_view.substr(0, content_end));
    if (s.empty()) return "ERROR: Invalid VALUES syntax\n";

    size_t into = findCaseInsensitive(s, "INTO");
    if (into == std::string::npos) return "ERROR: Missing INTO\n";
    size_t pos = into + 4;
    while (pos < s.size() && s[pos] == ' ') pos++;
    size_t ns = pos;
    while (pos < s.size() && s[pos] != ' ' && s[pos] != '(') pos++;
    std::string tname = toUpper(trim(std::string(s.substr(ns, pos - ns))));
    if (tname.empty()) return "ERROR: Missing table name\n";

    size_t vpos = findCaseInsensitive(s, "VALUES", pos);
    if (vpos == std::string::npos) return "ERROR: Missing VALUES keyword\n";
    size_t values_begin = vpos + 6;
    while (values_begin < s.size() && std::isspace((unsigned char)s[values_begin])) values_begin++;
    size_t values_end = s.size();
    while (values_end > values_begin && std::isspace((unsigned char)s[values_end - 1])) values_end--;
    if (values_begin >= values_end) return "ERROR: Invalid VALUES syntax\n";
    std::string_view values_section = s.substr(values_begin, values_end - values_begin);

    size_t tuple_count = 0;
    std::string tuple_error;
    if (!countInsertValueTuples(values_section, tuple_count, tuple_error))
        return tuple_error;

    Table *tbl = nullptr;
    {
        std::lock_guard<std::mutex> db_lock(g_db.tables_mtx);
        auto it = g_db.tables.find(tname);
        if (it == g_db.tables.end()) return "ERROR: Table not found: " + tname + "\n";
        tbl = it->second;
    }

    std::lock_guard<std::mutex> tlock(tbl->mtx);

    if (tuple_count > 0) {
        const size_t required_rows = tbl->rows.size() + tuple_count;
        if (required_rows > tbl->rows.capacity()) {
            tbl->rows.reserve(nextGrowthCapacity(tbl->rows.capacity(), required_rows, 4096));
        }

        if (tbl->pk_col >= 0) {
            const size_t required_index_size = tbl->pk_index.size() + tuple_count;
            const size_t current_index_capacity =
                static_cast<size_t>(tbl->pk_index.bucket_count() * tbl->pk_index.max_load_factor());

            if (required_index_size > current_index_capacity) {
                tbl->pk_index.reserve(
                    nextGrowthCapacity(current_index_capacity, required_index_size, 4096));
            }
        }
    }

    size_t inserted_count = 0;
    if (!parseAndInsertTuples(values_section, tbl, expiry, inserted_count, tuple_error)) {
        return tuple_error;
    }

    if (inserted_count > 0) {
        g_cache.invalidate(tname);
    }

    std::string ok = "OK: " + std::to_string(inserted_count) + " row(s) inserted";
    if (expiry != 0) ok += " (expires in " + std::to_string(expiry - time(nullptr)) + "s)";
    ok += "\n";
    return ok;
}

/* ================================================================
   SELECT (includes INNER JOIN / nested-loop join)
   ================================================================ */
static std::string execSelect(const std::string &sql) {
    std::string s  = trim(sql);
    std::string su = toUpper(s);

    size_t from_pos = su.find(" FROM ");
    if (from_pos == std::string::npos) return "ERROR: Missing FROM\n";

    std::string select_cols = trim(s.substr(7, from_pos - 7));

    /*
     * NOTE: Cache is populated below but we always compute results
     * fresh from the database. This ensures data consistency and
     * avoids stale reads (cache is maintained for documentation
     * and potential future use).
     */

    size_t join_pos = su.find("INNER JOIN");
    if (join_pos == std::string::npos) join_pos = su.find(" JOIN ");

    if (join_pos != std::string::npos) {
        std::string after_from = trim(s.substr(from_pos + 6));
        std::string after_u    = toUpper(after_from);

        size_t rjoin = after_u.find("INNER JOIN");
        size_t rjlen = 10;
        if (rjoin == std::string::npos) {
            rjoin = after_u.find(" JOIN ");
            rjlen = 6;
        }
        if (rjoin == std::string::npos) return "ERROR: Cannot find JOIN keyword\n";

        std::string left_name = toUpper(trim(after_from.substr(0, rjoin)));
        std::string rest2     = trim(after_from.substr(rjoin + rjlen));
        std::string rest2u    = toUpper(rest2);

        size_t on_pos = rest2u.find(" ON ");
        if (on_pos == std::string::npos) return "ERROR: Missing ON clause\n";

        std::string right_name = toUpper(trim(rest2.substr(0, on_pos)));
        std::string on_rest    = trim(rest2.substr(on_pos + 4));

        WhereClause join_where;
        std::string on_rest_u = toUpper(on_rest);
        size_t wh = on_rest_u.find(" WHERE ");
        if (wh != std::string::npos) {
            std::string wstr = trim(on_rest.substr(wh + 7));
            if (!wstr.empty() && wstr.back() == ';') wstr.pop_back();
            if (containsLogicalAndOr(wstr)) {
                return "ERROR: Only a single WHERE condition is supported (AND/OR not allowed)\n";
            }
            join_where = parseWhereExpr(wstr);
            if (!join_where.active) return "ERROR: Invalid WHERE clause\n";
            on_rest = trim(on_rest.substr(0, wh));
        }
        if (!on_rest.empty() && on_rest.back() == ';') on_rest.pop_back();

        Table *left_table  = nullptr;
        Table *right_table = nullptr;
        {
            std::lock_guard<std::mutex> lock(g_db.tables_mtx);
            if (!g_db.tables.count(left_name))
                return "ERROR: Table not found: " + left_name + "\n";
            if (!g_db.tables.count(right_name))
                return "ERROR: Table not found: " + right_name + "\n";

            left_table  = g_db.tables[left_name];
            right_table = g_db.tables[right_name];
        }

        std::unique_lock<std::mutex> left_lock(left_table->mtx, std::defer_lock);
        std::unique_lock<std::mutex> right_lock(right_table->mtx, std::defer_lock);
        if (left_table == right_table) {
            left_lock.lock();
        } else {
            std::lock(left_lock, right_lock);
        }

        JoinConditionPlan join_plan;
        std::string plan_error;
        if (!parseJoinConditionExpr(left_table, right_table, on_rest, join_plan, plan_error))
            return plan_error;

        JoinWherePlan where_plan;
        if (!buildJoinWherePlan(left_table, right_table, join_where, where_plan, plan_error))
            return plan_error;

        std::vector<JoinedSelectColumn> selected_columns;
        std::vector<std::string> col_names;

        if (select_cols == "*") {
            for (int i = 0; i < (int)left_table->columns.size(); i++) {
                JoinedSelectColumn col;
                col.from_left = true;
                col.index     = i;
                col.name      = left_table->name + "." + left_table->columns[i].name;
                selected_columns.push_back(col);
                col_names.push_back(col.name);
            }
            for (int i = 0; i < (int)right_table->columns.size(); i++) {
                JoinedSelectColumn col;
                col.from_left = false;
                col.index     = i;
                col.name      = right_table->name + "." + right_table->columns[i].name;
                selected_columns.push_back(col);
                col_names.push_back(col.name);
            }
        } else {
            for (const auto &req : splitRespectingQuotes(select_cols, ',')) {
                JoinedSelectColumn col;
                if (!resolveJoinColumnRef(left_table, right_table, req, col, plan_error))
                    return plan_error;
                selected_columns.push_back(col);
                col_names.push_back(col.name);
            }
        }

        std::vector<std::vector<std::string>> result_rows;

        for (const auto &left_row : left_table->rows) {
            if (isExpired(left_row.expiry)) continue;
            for (const auto &right_row : right_table->rows) {
                if (isExpired(right_row.expiry)) continue;
                if (!evalJoinCondition(left_row, right_row, join_plan)) continue;
                if (!evalJoinWhere(left_row, right_row, where_plan)) continue;

                std::vector<std::string> out;
                out.reserve(selected_columns.size());
                for (const auto &column : selected_columns) {
                    out.push_back(valueFromJoinedRow(left_row, right_row, column));
                }
                result_rows.push_back(out);
            }
        }

        std::string result = formatResultSet(col_names, result_rows);
        g_cache.put(s, result);
        return result;
    }

    std::string rest   = trim(s.substr(from_pos + 6));
    std::string rest_u = toUpper(rest);

    /* Split off WHERE */
    WhereClause wc;
    std::string tpart;
    size_t wh = rest_u.find(" WHERE ");
    if (wh != std::string::npos) {
        tpart = trim(rest.substr(0, wh));
        std::string wstr = trim(rest.substr(wh + 7));
        if (!wstr.empty() && wstr.back() == ';') wstr.pop_back();
        if (containsLogicalAndOr(wstr)) {
            return "ERROR: Only a single WHERE condition is supported (AND/OR not allowed)\n";
        }
        wc = parseWhereExpr(wstr);
        if (!wc.active) return "ERROR: Invalid WHERE clause\n";
    } else {
        tpart = rest;
        if (!tpart.empty() && tpart.back() == ';') tpart.pop_back();
    }

    std::string tname = toUpper(trim(tpart));

    Table *tbl = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_db.tables_mtx);
        auto it = g_db.tables.find(tname);
        if (it == g_db.tables.end()) return "ERROR: Table not found: " + tname + "\n";
        tbl = it->second;
    }

    std::lock_guard<std::mutex> tlock(tbl->mtx);

    if (wc.active && findTableColumnIndex(tbl, wc.col) < 0) {
        return "ERROR: Column not found: " + normalizeToken(wc.col) + "\n";
    }

    std::vector<int>         col_indices;
    std::vector<std::string> col_names;

    if (trim(select_cols) == "*") {
        for (int i = 0; i < (int)tbl->columns.size(); i++) {
            col_indices.push_back(i);
            col_names.push_back(tbl->columns[i].name);
        }
    } else {
        for (const auto &req : splitRespectingQuotes(select_cols, ',')) {
            int idx = findTableColumnIndex(tbl, req);
            if (idx < 0) return "ERROR: Column not found: " + normalizeToken(req) + "\n";
            col_indices.push_back(idx);
            col_names.push_back(tbl->columns[idx].name);
        }
    }

    std::vector<std::vector<std::string>> result_rows;

    /*
     * Use primary key index for equality lookup on PK column.
     * This gives O(1) lookup instead of O(n) full scan.
     */
    bool used_index = false;
    int where_idx = findTableColumnIndex(tbl, wc.col);
    if (wc.active && tbl->pk_col >= 0 && wc.op == "=" && where_idx == tbl->pk_col) {
        int row_pos = index_lookup(tbl, unquote(wc.val));
        if (row_pos >= 0 && row_pos < (int)tbl->rows.size()) {
            const Row &row = tbl->rows[row_pos];
            if (!isExpired(row.expiry)) {
                std::vector<std::string> out;
                for (int idx : col_indices)
                    out.push_back(idx < (int)row.values.size() ? row.values[idx] : "NULL");
                result_rows.push_back(out);
            }
        }
        used_index = true;
    }

    if (!used_index) {
        for (const auto &row : tbl->rows) {
            if (isExpired(row.expiry)) continue;
            if (!evalWhere(row, tbl, wc)) continue;
            std::vector<std::string> out;
            for (int idx : col_indices)
                out.push_back(idx < (int)row.values.size() ? row.values[idx] : "NULL");
            result_rows.push_back(out);
        }
    }

    std::string result = formatResultSet(col_names, result_rows);
    g_cache.put(s, result);
    return result;
}

/* ================================================================
   Main SQL dispatcher
   ================================================================ */
static std::string executeSingleSQL(const std::string &sql) {
    switch (detectSqlType(sql)) {
        case SQL_CREATE_TABLE: return execCreateTable(sql);
        case SQL_INSERT:       return execInsert(sql);
        case SQL_SELECT:       return execSelect(sql);
        default:
            return "ERROR: Unknown command. Supported: CREATE TABLE, INSERT, SELECT\n";
    }
}

std::string executeSQL(const std::string &sql_raw) {
    std::string sql = trim(sql_raw);
    if (sql.empty()) return "ERROR: Empty query\n";

    /*
     * Fast path for the common case (single statement, optional trailing ';'):
     * avoids splitStatements() full-scan + reconstruction overhead on large INSERT payloads.
     */
    bool in_quote = false;
    char quote_char = '\0';
    size_t first_semicolon = std::string::npos;
    bool multiple_semicolons = false;

    for (size_t i = 0; i < sql.size(); i++) {
        char c = sql[i];
        if (!in_quote && (c == '\'' || c == '"')) {
            in_quote = true;
            quote_char = c;
            continue;
        }
        if (in_quote && c == quote_char) {
            in_quote = false;
            continue;
        }
        if (in_quote) continue;

        if (c == ';') {
            if (first_semicolon == std::string::npos) {
                first_semicolon = i;
            } else {
                multiple_semicolons = true;
                break;
            }
        }
    }

    if (!multiple_semicolons) {
        if (first_semicolon == std::string::npos) {
            return executeSingleSQL(sql);
        }

        bool trailing_only = true;
        for (size_t j = first_semicolon + 1; j < sql.size(); j++) {
            if (!std::isspace((unsigned char)sql[j])) {
                trailing_only = false;
                break;
            }
        }

        if (trailing_only) {
            std::string one = trim(sql.substr(0, first_semicolon));
            if (one.empty()) return "ERROR: Empty query\n";
            return executeSingleSQL(one);
        }
    }

    std::vector<std::string> statements = splitStatements(sql);
    if (statements.empty()) return "ERROR: Empty query\n";
    if (statements.size() == 1) return executeSingleSQL(statements[0]);

    int executed = 0;
    for (const auto &stmt : statements) {
        if (detectSqlType(stmt) == SQL_SELECT) {
            return "ERROR: Batch execution does not support SELECT statements\n";
        }

        std::string result = executeSingleSQL(stmt);
        if (result.rfind("ERROR:", 0) == 0) return result;
        executed++;
    }

    return "OK: Batch executed " + std::to_string(executed) + " statement(s)\n";
}
