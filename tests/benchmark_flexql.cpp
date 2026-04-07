#include <iostream>
#include <chrono>
#include <string>
#include <sstream>
#include <vector>
#include <cstdlib>
#include <limits>
#include "flexql.h"

using namespace std;
using namespace std::chrono;

static const long long DEFAULT_INSERT_ROWS = 10000000LL; // 1 crore rows by default
static const int LARGE_INSERT_BATCH_SIZE = 50000; // tuned for higher throughput on 1 crore row benchmarks

struct QueryStats {
    long long rows = 0;
};

static int count_rows_callback(void *data, int argc, char **argv, char **azColName) {
    (void)argc;
    (void)argv;
    (void)azColName;
    QueryStats *stats = static_cast<QueryStats*>(data);
    if (stats) {
        stats->rows++;
    }
    return 0;
}

static bool parse_positive_ll(const char *text, long long &out) {
    if (!text || !*text) return false;
    char *end = nullptr;
    long long value = strtoll(text, &end, 10);
    if (end == text || *end != '\0' || value <= 0) return false;
    out = value;
    return true;
}

static bool parse_port(const char *text, int &out_port) {
    long long port_value = 0;
    if (!parse_positive_ll(text, port_value)) return false;
    if (port_value > 65535) return false;
    out_port = static_cast<int>(port_value);
    return true;
}

static bool parse_positive_int(const char *text, int &out) {
    long long value = 0;
    if (!parse_positive_ll(text, value)) return false;
    if (value > std::numeric_limits<int>::max()) return false;
    out = static_cast<int>(value);
    return true;
}

static int choose_insert_batch_size(long long target_rows) {
    if (target_rows >= 10000000LL) return LARGE_INSERT_BATCH_SIZE;
    if (target_rows >= 1000000LL) return 20000;
    return 2000;
}

static inline void append_u64(std::string &out, unsigned long long value) {
    char buf[32];
    char *p = buf + sizeof(buf);
    do {
        *--p = static_cast<char>('0' + (value % 10ULL));
        value /= 10ULL;
    } while (value > 0);
    out.append(p, static_cast<size_t>((buf + sizeof(buf)) - p));
}

static bool run_exec(FlexQL *db, const string &sql, const string &label) {
    char *errMsg = nullptr;
    auto start = high_resolution_clock::now();
    int rc = flexql_exec(db, sql.c_str(), nullptr, nullptr, &errMsg);
    auto end = high_resolution_clock::now();
    long long elapsed = duration_cast<milliseconds>(end - start).count();

    if (rc != FLEXQL_OK) {
        cout << "[FAIL] " << label << " -> " << (errMsg ? errMsg : "unknown error") << "\n";
        if (errMsg) {
            flexql_free(errMsg);
        }
        return false;
    }

    cout << "[PASS] " << label << " (" << elapsed << " ms)\n";
    return true;
}

static bool run_query(FlexQL *db, const string &sql, const string &label) {
    QueryStats stats;
    char *errMsg = nullptr;
    auto start = high_resolution_clock::now();
    int rc = flexql_exec(db, sql.c_str(), count_rows_callback, &stats, &errMsg);
    auto end = high_resolution_clock::now();
    long long elapsed = duration_cast<milliseconds>(end - start).count();

    if (rc != FLEXQL_OK) {
        cout << "[FAIL] " << label << " -> " << (errMsg ? errMsg : "unknown error") << "\n";
        if (errMsg) {
            flexql_free(errMsg);
        }
        return false;
    }

    cout << "[PASS] " << label << " | rows=" << stats.rows << " | " << elapsed << " ms\n";
    return true;
}

static bool query_rows(FlexQL *db, const string &sql, vector<string> &out_rows) {
    struct Collector {
        vector<string> rows;
    } collector;

    auto cb = [](void *data, int argc, char **argv, char **azColName) -> int {
        (void)azColName;
        Collector *c = static_cast<Collector*>(data);
        string row;
        for (int i = 0; i < argc; ++i) {
            if (i > 0) {
                row += "|";
            }
            row += (argv[i] ? argv[i] : "NULL");
        }
        c->rows.push_back(row);
        return 0;
    };

    char *errMsg = nullptr;
    int rc = flexql_exec(db, sql.c_str(), cb, &collector, &errMsg);
    if (rc != FLEXQL_OK) {
        cout << "[FAIL] " << sql << " -> " << (errMsg ? errMsg : "unknown error") << "\n";
        if (errMsg) {
            flexql_free(errMsg);
        }
        return false;
    }

    out_rows = collector.rows;
    return true;
}

static bool assert_rows_equal(const string &label, const vector<string> &actual, const vector<string> &expected) {
    if (actual == expected) {
        cout << "[PASS] " << label << "\n";
        return true;
    }

    cout << "[FAIL] " << label << "\n";
    cout << "Expected (" << expected.size() << "):\n";
    for (const auto &r : expected) {
        cout << "  " << r << "\n";
    }
    cout << "Actual (" << actual.size() << "):\n";
    for (const auto &r : actual) {
        cout << "  " << r << "\n";
    }
    return false;
}

static bool expect_query_failure(FlexQL *db, const string &sql, const string &label) {
    char *errMsg = nullptr;
    int rc = flexql_exec(db, sql.c_str(), nullptr, nullptr, &errMsg);
    if (rc == FLEXQL_OK) {
        cout << "[FAIL] " << label << " (expected failure, got success)\n";
        return false;
    }
    if (errMsg) {
        flexql_free(errMsg);
    }
    cout << "[PASS] " << label << "\n";
    return true;
}

static bool assert_row_count(const string &label, const vector<string> &rows, size_t expected_count) {
    if (rows.size() == expected_count) {
        cout << "[PASS] " << label << "\n";
        return true;
    }

    cout << "[FAIL] " << label << " (expected " << expected_count << ", got " << rows.size() << ")\n";
    return false;
}

static bool run_data_level_unit_tests(FlexQL *db) {
    cout << "\n[[...Running Unit Tests...]]\n\n";

    bool all_ok = true;
    int total_tests = 0;
    int failed_tests = 0;

    auto record = [&](bool result) {
        total_tests++;
        if (!result) {
            all_ok = false;
            failed_tests++;
        }
    };

    record(run_exec(
            db,
            "CREATE TABLE TEST_USERS(ID DECIMAL, NAME VARCHAR(64), BALANCE DECIMAL, EXPIRES_AT DECIMAL);",
            "CREATE TABLE TEST_USERS"));

    auto insert_test_user = [&](long long id, const string &name, long long balance, long long expires_at) -> bool {
        stringstream ss;
        ss << "INSERT INTO TEST_USERS VALUES ("
           << id << ", '" << name << "', " << balance << ", " << expires_at << ");";
        return run_exec(db, ss.str(), "INSERT TEST_USERS ID=" + to_string(id));
    };

    record(insert_test_user(1, "Alice", 1200, 1893456000));
    record(insert_test_user(2, "Bob", 450, 1893456000));
    record(insert_test_user(3, "Carol", 2200, 1893456000));
    record(insert_test_user(4, "Dave", 800, 1893456000));

    vector<string> rows;

    bool q0 = query_rows(db, "SELECT * FROM TEST_USERS;", rows);
    record(q0);
    if (q0) {
        record(assert_rows_equal("Basic SELECT * validation", rows, {"1|Alice|1200|1893456000", "2|Bob|450|1893456000", "3|Carol|2200|1893456000", "4|Dave|800|1893456000"}));
    }

    bool q1 = query_rows(db, "SELECT NAME, BALANCE FROM TEST_USERS WHERE ID = 2;", rows);
    record(q1);
    if (q1) {
        record(assert_rows_equal("Single-row value validation", rows, {"Bob|450"}));
    }

    bool q2 = query_rows(db, "SELECT NAME FROM TEST_USERS WHERE BALANCE > 1000;", rows);
    record(q2);
    if (q2) {
        record(assert_rows_equal("Filtered rows validation", rows, {"Alice", "Carol"}));
    }

    bool q4 = query_rows(db, "SELECT ID FROM TEST_USERS WHERE BALANCE > 5000;", rows);
    record(q4);
    if (q4) {
        record(assert_row_count("Empty result-set validation", rows, 0));
    }

    record(run_exec(
            db,
            "CREATE TABLE TEST_ORDERS(ORDER_ID DECIMAL, USER_ID DECIMAL, AMOUNT DECIMAL, EXPIRES_AT DECIMAL);",
            "CREATE TABLE TEST_ORDERS"));

    record(run_exec(
            db,
            "INSERT INTO TEST_ORDERS VALUES (101, 1, 50, 1893456000);",
            "INSERT TEST_ORDERS ORDER_ID=101"));

    record(run_exec(
            db,
            "INSERT INTO TEST_ORDERS VALUES (102, 1, 150, 1893456000);",
            "INSERT TEST_ORDERS ORDER_ID=102"));

    record(run_exec(
            db,
            "INSERT INTO TEST_ORDERS VALUES (103, 3, 500, 1893456000);",
            "INSERT TEST_ORDERS ORDER_ID=103"));


    bool q7 = query_rows(
            db,
            "SELECT TEST_USERS.NAME, TEST_ORDERS.AMOUNT "
            "FROM TEST_USERS INNER JOIN TEST_ORDERS ON TEST_USERS.ID = TEST_ORDERS.USER_ID "
            "WHERE TEST_ORDERS.AMOUNT > 900;",
            rows);
    record(q7);
    if (q7) {
        record(assert_row_count("Join with no matches validation", rows, 0));
    }

    record(expect_query_failure(db, "SELECT UNKNOWN_COLUMN FROM TEST_USERS;", "Invalid SQL should fail"));
    record(expect_query_failure(db, "SELECT * FROM MISSING_TABLE;", "Missing table should fail"));

    int passed_tests = total_tests - failed_tests;
    cout << "\nUnit Test Summary: " << passed_tests << "/" << total_tests << " passed, "
         << failed_tests << " failed.\n\n";

    return all_ok;
}

static bool run_insert_benchmark(FlexQL *db, long long target_rows, int forced_batch_size) {
    if (!run_exec(
            db,
            "CREATE TABLE BIG_USERS(ID DECIMAL, NAME VARCHAR(64), EMAIL VARCHAR(64), BALANCE DECIMAL, EXPIRES_AT DECIMAL);",
            "CREATE TABLE BIG_USERS")) {
        return false;
    }

    const int batch_size = (forced_batch_size > 0)
                         ? forced_batch_size
                         : choose_insert_batch_size(target_rows);

    cout << "\nStarting insertion benchmark for " << target_rows << " rows...\n";
    cout << "Batch size: " << batch_size << "\n";
    auto bench_start = high_resolution_clock::now();

    long long inserted = 0;
    long long progress_step = target_rows / 10;
    if (progress_step <= 0) {
        progress_step = 1;
    }
    long long next_progress = progress_step;

    string sql;
    const size_t estimated_row_chars = 42;
    sql.reserve(static_cast<size_t>(batch_size) * estimated_row_chars + 64);

    while (inserted < target_rows) {
        sql.clear();
        sql += "INSERT INTO BIG_USERS VALUES ";

        int in_batch = 0;
        while (in_batch < batch_size && inserted < target_rows) {
            long long id = inserted + 1;
            if (in_batch > 0) {
                sql.push_back(',');
            }

            sql.push_back('(');
            append_u64(sql, static_cast<unsigned long long>(id));
            sql += ",'user','user@mail.com',1000,1893456000)";

            inserted++;
            in_batch++;
        }
        sql.push_back(';');

        char *errMsg = nullptr;
        if (flexql_exec(db, sql.c_str(), nullptr, nullptr, &errMsg) != FLEXQL_OK) {
            cout << "[FAIL] INSERT BIG_USERS batch -> " << (errMsg ? errMsg : "unknown error") << "\n";
            if (errMsg) {
                flexql_free(errMsg);
            }
            return false;
        }

        if (inserted >= next_progress || inserted == target_rows) {
            cout << "Progress: " << inserted << "/" << target_rows << "\n";
            next_progress += progress_step;
        }
    }

    auto bench_end = high_resolution_clock::now();
    long long elapsed = duration_cast<milliseconds>(bench_end - bench_start).count();
    long long throughput = (elapsed > 0) ? (target_rows * 1000LL / elapsed) : target_rows;

    cout << "[PASS] INSERT benchmark complete\n";
    cout << "Rows inserted: " << target_rows << "\n";
    cout << "Elapsed: " << elapsed << " ms\n";
    cout << "Throughput: " << throughput << " rows/sec\n";

    return true;
}

int main(int argc, char **argv) {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    FlexQL *db = nullptr;
    long long insert_rows = DEFAULT_INSERT_ROWS;
    bool run_unit_tests_only = false;
    string host = "127.0.0.1";
    int port = 9000;
    int forced_batch_size = 0;
    int next_arg = 1;

    if (argc > 1) {
        string arg1 = argv[1];
        if (arg1 == "--unit-test") {
            run_unit_tests_only = true;
            next_arg = 2;
        } else {
            if (!parse_positive_ll(argv[1], insert_rows)) {
                cout << "Invalid row count. Use a positive integer or --unit-test.\n";
                return 1;
            }
            next_arg = 2;
        }
    }

    if (argc > next_arg) {
        host = argv[next_arg];
        next_arg++;
    }

    if (argc > next_arg) {
        if (!parse_port(argv[next_arg], port)) {
            cout << "Invalid port. Use an integer in range 1-65535.\n";
            return 1;
        }
        next_arg++;
    }

    if (argc > next_arg) {
        if (!parse_positive_int(argv[next_arg], forced_batch_size)) {
            cout << "Invalid batch size. Use a positive integer.\n";
            return 1;
        }
        next_arg++;
    }

    if (argc > next_arg) {
        cout << "Usage: benchmark-flexql.exe [rows|--unit-test] [host] [port] [batch_size]\n";
        return 1;
    }

    if (flexql_open(host.c_str(), port, &db) != FLEXQL_OK) {
        cout << "Cannot open FlexQL at " << host << ":" << port << "\n";
        return 1;
    }

    cout << "Connected to FlexQL at " << host << ":" << port << "\n";

    if (run_unit_tests_only) {
        bool ok = run_data_level_unit_tests(db);
        flexql_close(db);
        return ok ? 0 : 1;
    }

    cout << "Running SQL subset checks plus insertion benchmark...\n";
    cout << "Target insert rows: " << insert_rows << "\n\n";

    if (!run_insert_benchmark(db, insert_rows, forced_batch_size)) {
        flexql_close(db);
        return 1;
    }


    if (!run_data_level_unit_tests(db)) {
        flexql_close(db);
        return 1;
    }

    flexql_close(db);
    return 0;
}
