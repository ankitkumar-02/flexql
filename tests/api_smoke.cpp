#include "../include/common/flexql.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

struct CallbackState {
    int  rows_seen = 0;
    bool abort_after_first = false;
};

static int count_rows(void *arg, int, char **, char **) {
    CallbackState *state = static_cast<CallbackState *>(arg);
    state->rows_seen++;
    return state->abort_after_first ? 1 : 0;
}

static void fail_and_exit(const char *message) {
    std::fprintf(stderr, "FAIL: %s\n", message);
    std::exit(1);
}

static void exec_or_fail(
    FlexQL *db,
    const char *sql,
    int (*callback)(void *, int, char **, char **) = nullptr,
    void *arg = nullptr)
{
    char *errmsg = nullptr;
    int rc = flexql_exec(db, sql, callback, arg, &errmsg);
    if (rc != FLEXQL_OK) {
        std::fprintf(stderr, "SQL failed: %s\n", sql);
        std::fprintf(stderr, "Error: %s\n", errmsg ? errmsg : "(unknown)");
        flexql_free(errmsg);
        std::exit(1);
    }
}

static void expect_error(FlexQL *db, const char *sql) {
    char *errmsg = nullptr;
    int rc = flexql_exec(db, sql, nullptr, nullptr, &errmsg);
    if (rc == FLEXQL_OK) {
        std::fprintf(stderr, "Expected error but succeeded: %s\n", sql);
        std::exit(1);
    }
    flexql_free(errmsg);
}

int main(int argc, char **argv) {
    const char *host = argc > 1 ? argv[1] : "127.0.0.1";
    int port = argc > 2 ? std::atoi(argv[2]) : 9000;

    FlexQL *db = nullptr;
    if (flexql_open(host, port, &db) != FLEXQL_OK) {
        fail_and_exit("Unable to connect to FlexQL server");
    }

    exec_or_fail(db, "CREATE TABLE STUDENT(ID DECIMAL PRIMARY KEY NOT NULL, NAME VARCHAR(50) NOT NULL);");
    exec_or_fail(db, "INSERT INTO STUDENT VALUES(1,'Alice');");
    exec_or_fail(db, "INSERT INTO STUDENT VALUES(2,'Bob');");

    CallbackState select_state;
    exec_or_fail(db, "SELECT * FROM STUDENT;", count_rows, &select_state);
    if (select_state.rows_seen != 2) fail_and_exit("Expected 2 rows from STUDENT select");

    expect_error(db, "INSERT INTO STUDENT VALUES(1,'Duplicate');");
    expect_error(db, "INSERT INTO STUDENT VALUES('oops','Bad');");
    expect_error(db, "SELECT * FROM STUDENT WHERE ID = 1 AND NAME = 'Alice';");

    exec_or_fail(db, "CREATE TABLE COURSE(STUDENT_ID DECIMAL NOT NULL, COURSE VARCHAR(50) NOT NULL);");
    exec_or_fail(db, "INSERT INTO COURSE VALUES(1,'DBMS');");
    exec_or_fail(db, "INSERT INTO COURSE VALUES(2,'OS');");

    CallbackState join_state;
    exec_or_fail(
        db,
        "SELECT * FROM STUDENT INNER JOIN COURSE ON STUDENT.ID = COURSE.STUDENT_ID;",
        count_rows,
        &join_state);
    if (join_state.rows_seen != 2) fail_and_exit("Expected 2 joined rows");

    CallbackState abort_state;
    abort_state.abort_after_first = true;
    exec_or_fail(db, "SELECT * FROM STUDENT;", count_rows, &abort_state);
    if (abort_state.rows_seen != 1) fail_and_exit("Callback abort did not stop after first row");

    exec_or_fail(db, "INSERT INTO STUDENT VALUES(99,'Temp') EXPIRY 1;");
    std::this_thread::sleep_for(std::chrono::seconds(2));

    CallbackState expiry_state;
    exec_or_fail(db, "SELECT * FROM STUDENT WHERE ID = 99;", count_rows, &expiry_state);
    if (expiry_state.rows_seen != 0) fail_and_exit("Expired row should not be visible");

    if (flexql_close(db) != FLEXQL_OK) {
        fail_and_exit("flexql_close failed");
    }

    std::puts("PASS: FlexQL API smoke test completed successfully.");
    return 0;
}
