#include "../../include/parser/parser.h"
#include "../../include/utils/utils.h"
#include <algorithm>
#include <sstream>
#include <cstring>
#include <cctype>

/* ---- Parser utilities ---- */

std::string toUpper(const std::string &s) {
    std::string r = s;
    std::transform(r.begin(), r.end(), r.begin(), ::toupper);
    return r;
}

std::string trim(const std::string &s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string unquote(const std::string &s) {
    if (s.size() >= 2 &&
       ((s.front() == '\'' && s.back() == '\'') ||
        (s.front() == '"'  && s.back() == '"')))
        return s.substr(1, s.size() - 2);
    return s;
}

std::vector<std::string> splitRespectingQuotes(const std::string &s, char delim) {
    std::vector<std::string> result;
    std::string cur;
    bool in_quote = false;
    char qchar    = 0;
    for (char c : s) {
        if (!in_quote && (c == '\'' || c == '"')) { in_quote = true;  qchar = c; cur += c; }
        else if (in_quote && c == qchar)           { in_quote = false; cur += c; }
        else if (!in_quote && c == delim)          { result.push_back(trim(cur)); cur.clear(); }
        else                                        { cur += c; }
    }
    if (!cur.empty()) result.push_back(trim(cur));
    return result;
}

WhereClause parseWhereExpr(const std::string &expr) {
    WhereClause wc;
    if (trim(expr).empty()) return wc;
    /* Try operators in order (longest first to avoid prefix collisions) */
    const char *ops[] = {"!=", ">=", "<=", "=", ">", "<", nullptr};
    for (int i = 0; ops[i]; i++) {
        size_t p = expr.find(ops[i]);
        if (p != std::string::npos) {
            wc.active = true;
            wc.col    = trim(expr.substr(0, p));
            wc.op     = ops[i];
            wc.val    = trim(expr.substr(p + strlen(ops[i])));
            return wc;
        }
    }
    return wc;
}

SqlType detectSqlType(const std::string &sql) {
    size_t i = 0;
    while (i < sql.size() && std::isspace((unsigned char)sql[i])) i++;

    auto starts_with_ci = [&](const char *keyword) -> bool {
        for (size_t k = 0; keyword[k] != '\0'; k++) {
            if (i + k >= sql.size()) return false;
            if (std::toupper((unsigned char)sql[i + k]) != keyword[k]) return false;
        }
        return true;
    };

    if (starts_with_ci("CREATE")) return SQL_CREATE_TABLE;
    if (starts_with_ci("INSERT")) return SQL_INSERT;
    if (starts_with_ci("SELECT")) return SQL_SELECT;
    return SQL_UNKNOWN;
}

/* ---- Utils ---- */

std::string formatResultSet(
    const std::vector<std::string> &col_names,
    const std::vector<std::vector<std::string>> &rows)
{
    std::string out;
    for (const auto &row : rows) {
        for (size_t i = 0; i < col_names.size(); i++) {
            out += col_names[i] + " = ";
            out += (i < row.size() ? row[i] : "NULL");
            out += "\n";
        }
        out += "\n"; /* blank line between rows */
    }
    out += "OK: " + std::to_string(rows.size()) + " row(s) returned\n";
    return out;
}

bool compareValues(const std::string &a, const std::string &op, const std::string &b) {
    if (op == "=")  return a == b;
    if (op == "!=") return a != b;
    /* Try numeric comparison */
    try {
        double da = std::stod(a), db = std::stod(b);
        if (op == ">")  return da >  db;
        if (op == "<")  return da <  db;
        if (op == ">=") return da >= db;
        if (op == "<=") return da <= db;
    } catch (...) {
        /* Fall back to string comparison */
        if (op == ">")  return a >  b;
        if (op == "<")  return a <  b;
        if (op == ">=") return a >= b;
        if (op == "<=") return a <= b;
    }
    return false;
}
