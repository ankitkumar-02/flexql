#include "../include/common/flexql.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono;

struct CountState {
    int rows = 0;
};

static int count_rows(void *arg, int, char **, char **) {
    CountState *state = static_cast<CountState *>(arg);
    state->rows++;
    return 0;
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

static FlexQL *open_or_fail(const char *host, int port) {
    FlexQL *db = nullptr;
    if (flexql_open(host, port, &db) != FLEXQL_OK) {
        fail_and_exit("Unable to connect to FlexQL server");
    }
    return db;
}

int main(int argc, char **argv) {
    const char *host = argc > 1 ? argv[1] : "127.0.0.1";
    int port = argc > 2 ? std::atoi(argv[2]) : 9000;

    FlexQL *admin = open_or_fail(host, port);
    exec_or_fail(admin, "CREATE TABLE CONCURRENT_USERS(ID DECIMAL PRIMARY KEY NOT NULL, NAME VARCHAR(32) NOT NULL);");
    exec_or_fail(admin, "INSERT INTO CONCURRENT_USERS VALUES (1, 'seed');");

    /*
     * Multi-client responsiveness check:
     * - A blocker client holds one connection idle for 2.5 seconds.
     * - A second client should still be served quickly if server handles clients concurrently.
     */
    std::atomic<bool> blocker_connected(false);
    std::atomic<long long> worker_elapsed_ms(-1);

    std::thread blocker([&]() {
        FlexQL *db = open_or_fail(host, port);
        blocker_connected.store(true);
        std::this_thread::sleep_for(milliseconds(2500));
        exec_or_fail(db, "SELECT * FROM CONCURRENT_USERS;");
        flexql_close(db);
    });

    auto wait_start = steady_clock::now();
    while (!blocker_connected.load()) {
        std::this_thread::sleep_for(milliseconds(10));
        if (duration_cast<seconds>(steady_clock::now() - wait_start).count() > 5) {
            fail_and_exit("Timeout waiting for blocker client setup");
        }
    }

    std::thread worker([&]() {
        auto t0 = steady_clock::now();
        FlexQL *db = open_or_fail(host, port);
        exec_or_fail(db, "SELECT * FROM CONCURRENT_USERS;");
        flexql_close(db);
        auto t1 = steady_clock::now();
        worker_elapsed_ms.store(duration_cast<milliseconds>(t1 - t0).count());
    });

    worker.join();
    blocker.join();

    if (worker_elapsed_ms.load() < 0) {
        fail_and_exit("Worker timing capture failed");
    }
    if (worker_elapsed_ms.load() > 1800) {
        std::fprintf(stderr, "Observed worker latency: %lld ms\n", worker_elapsed_ms.load());
        fail_and_exit("Server did not respond concurrently to another client");
    }

    const int thread_count = 4;
    const int rows_per_thread = 250;
    const int batch_size = 50;
    std::vector<std::thread> writers;
    writers.reserve(thread_count);

    for (int t = 0; t < thread_count; t++) {
        writers.emplace_back([&, t]() {
            FlexQL *db = open_or_fail(host, port);
            int base_id = 2 + (t * rows_per_thread);

            for (int offset = 0; offset < rows_per_thread; offset += batch_size) {
                std::ostringstream ss;
                ss << "INSERT INTO CONCURRENT_USERS VALUES ";

                int in_batch = 0;
                while (in_batch < batch_size && (offset + in_batch) < rows_per_thread) {
                    int id = base_id + offset + in_batch;
                    if (in_batch > 0) ss << ",";
                    ss << "(" << id << ", 'u" << t << "')";
                    in_batch++;
                }
                ss << ";";
                exec_or_fail(db, ss.str().c_str());
            }

            flexql_close(db);
        });
    }

    for (auto &th : writers) {
        th.join();
    }

    CountState count_state;
    exec_or_fail(admin, "SELECT ID FROM CONCURRENT_USERS;", count_rows, &count_state);
    int expected_rows = 1 + (thread_count * rows_per_thread);
    if (count_state.rows != expected_rows) {
        std::fprintf(stderr, "Expected rows: %d, got: %d\n", expected_rows, count_state.rows);
        fail_and_exit("Concurrent insert row count mismatch");
    }

    CountState indexed_lookup;
    exec_or_fail(admin, "SELECT NAME FROM CONCURRENT_USERS WHERE ID = 200;", count_rows, &indexed_lookup);
    if (indexed_lookup.rows != 1) {
        fail_and_exit("Primary-key lookup failed after concurrent inserts");
    }

    if (flexql_close(admin) != FLEXQL_OK) {
        fail_and_exit("flexql_close failed");
    }

    std::printf("PASS: Concurrency smoke test completed successfully.\n");
    return 0;
}
