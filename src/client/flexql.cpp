/*
 * flexql.cpp
 * FlexQL Client Library
 * Implements: flexql_open, flexql_close, flexql_exec, flexql_free
 */

#include "../../include/network/network.h"
#include "../../include/common/flexql.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

/* Internal handle structure (hidden from user via opaque typedef) */
struct FlexQL {
    SOCKET sock;
    bool   wsa_ok;
};

/* ---- flexql_open ---- */
int flexql_open(const char *host, int port, FlexQL **db) {
    if (!host || !db) return FLEXQL_ERROR;

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return FLEXQL_ERROR;

    SOCKET sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock == INVALID_SOCKET) { WSACleanup(); return FLEXQL_ERROR; }

    /* Resolve address */
    struct addrinfo hints = {}, *res = nullptr;
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%d", port);

    if (getaddrinfo(host, port_str, &hints, &res) != 0) {
        closesocket(sock); WSACleanup(); return FLEXQL_ERROR;
    }

    if (connect(sock, res->ai_addr, (int)res->ai_addrlen) == SOCKET_ERROR) {
        freeaddrinfo(res); closesocket(sock); WSACleanup(); return FLEXQL_ERROR;
    }
    freeaddrinfo(res);

    FlexQL *handle = new FlexQL();
    handle->sock   = sock;
    handle->wsa_ok = true;
    *db = handle;
    return FLEXQL_OK;
}

/* ---- flexql_close ---- */
int flexql_close(FlexQL *db) {
    if (!db) return FLEXQL_ERROR;
    /* Send exit command */
    net_send_msg(db->sock, ".exit");
    closesocket(db->sock);
    if (db->wsa_ok) WSACleanup();
    delete db;
    return FLEXQL_OK;
}

/* ---- flexql_exec ---- */
int flexql_exec(
    FlexQL *db,
    const char *sql,
    int (*callback)(void *, int, char **, char **),
    void *arg,
    char **errmsg)
{
    if (!db || !sql) {
        if (errmsg) *errmsg = _strdup("Invalid database handle or SQL");
        return FLEXQL_ERROR;
    }

    /* Send SQL to server */
    if (net_send_msg(db->sock, sql) < 0) {
        if (errmsg) *errmsg = _strdup("Failed to send query to server");
        return FLEXQL_ERROR;
    }

    /* Receive response */
    std::string response = net_recv_msg(db->sock);
    if (response.empty()) {
        if (errmsg) *errmsg = _strdup("No response from server");
        return FLEXQL_ERROR;
    }

    /* Check for error */
    if (response.substr(0, 5) == "ERROR") {
        if (errmsg) *errmsg = _strdup(response.c_str());
        return FLEXQL_ERROR;
    }

    /* If no callback needed, we're done */
    if (!callback) return FLEXQL_OK;

    /*
     * Parse response into rows.
     * Format:
     *   COL_NAME = value\n
     *   COL_NAME = value\n
     *   \n                  <- blank line = end of row
     *   OK: N row(s) returned\n
     */
    std::vector<std::string> col_names_vec;
    std::vector<std::string> col_values_vec;
    bool aborted = false;

    auto flush_row = [&]() {
        if (col_names_vec.empty() || aborted) return;
        int count = (int)col_names_vec.size();
        char **names  = new char *[count];
        char **values = new char *[count];
        for (int i = 0; i < count; i++) {
            names[i]  = (char *)col_names_vec[i].c_str();
            values[i] = (char *)col_values_vec[i].c_str();
        }
        int rc = callback(arg, count, values, names);
        delete[] names;
        delete[] values;
        col_names_vec.clear();
        col_values_vec.clear();
        if (rc == 1) aborted = true;
    };

    size_t pos = 0;
    while (pos <= response.size()) {
        size_t newline = response.find('\n', pos);
        if (newline == std::string::npos) newline = response.size();
        std::string line = response.substr(pos, newline - pos);
        pos = newline + 1;

        if (!line.empty() && line.back() == '\r') line.pop_back();

        if (line.empty()) {
            flush_row();
            if (aborted) break;
        } else if (line.substr(0, 3) == "OK:") {
            flush_row();
            break;
        } else {
            size_t eq = line.find(" = ");
            if (eq != std::string::npos) {
                col_names_vec.push_back(line.substr(0, eq));
                col_values_vec.push_back(line.substr(eq + 3));
            }
        }
    }

    return FLEXQL_OK;
}

/* ---- flexql_free ---- */
void flexql_free(void *ptr) {
    if (ptr) free(ptr);
}
