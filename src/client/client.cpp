/*
 * client.cpp
 * FlexQL Interactive Terminal (REPL)
 * Uses the 4 required FlexQL APIs: flexql_open, flexql_exec, flexql_close, flexql_free
 *
 * Usage: flexql-client.exe <host> <port>
 *        Example: flexql-client.exe 127.0.0.1 9000
 */

#include "../../include/common/flexql.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

/* Callback: prints each result row to stdout */
int print_row(void *data, int col_count, char **values, char **col_names) {
    for (int i = 0; i < col_count; i++) {
        printf("%s = %s\n", col_names[i], values[i] ? values[i] : "NULL");
    }
    printf("\n");
    return 0; /* 0 = continue processing */
}

int main(int argc, char *argv[]) {
    const char *host = "127.0.0.1";
    int port = 9000;

    if (argc >= 2) host = argv[1];
    if (argc >= 3) port = atoi(argv[2]);

    /* Connect to server using the required API */
    FlexQL *db = nullptr;
    int rc = flexql_open(host, port, &db);
    if (rc != FLEXQL_OK) {
        fprintf(stderr, "\nCannot connect to FlexQL server at %s:%d\n", host, port);
        fprintf(stderr, "Make sure flexql-server.exe is running first!\n\n");
        return 1;
    }

    printf("\n================================================\n");
    printf("  Connected to FlexQL server at %s:%d\n", host, port);
    printf("================================================\n");
    printf("  Type SQL commands and press Enter.\n");
    printf("  Multi-line queries: end with semicolon ;\n");
    printf("  Type .exit to quit\n");
    printf("================================================\n\n");

    char line_buf[8192];
    std::string query;

    while (true) {
        /* Show prompt */
        if (query.empty())
            printf("flexql> ");
        else
            printf("     -> ");
        fflush(stdout);

        /* Read one line */
        if (!fgets(line_buf, sizeof(line_buf), stdin)) break;

        std::string line(line_buf);
        /* Trim trailing newline/carriage return */
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
            line.pop_back();
        if (line.empty()) continue;

        /* Check for exit command */
        if (line == ".exit" || line == ".EXIT" || line == "exit" || line == "EXIT") {
            printf("Connection closed\n");
            break;
        }

        /* Accumulate lines until we see a semicolon */
        if (!query.empty()) query += " ";
        query += line;

        /* Only execute when we have a complete statement (ends with ;) */
        if (query.find(';') == std::string::npos) {
            continue;
        }

        /* Execute using the required API */
        char *errmsg = nullptr;
        rc = flexql_exec(db, query.c_str(), print_row, nullptr, &errmsg);

        if (rc != FLEXQL_OK) {
            fprintf(stderr, "Error: %s\n", errmsg ? errmsg : "Unknown error");
            flexql_free(errmsg); /* Free using the required API */
        }

        query.clear();
    }

    /* Disconnect using the required API */
    flexql_close(db);
    return 0;
}
