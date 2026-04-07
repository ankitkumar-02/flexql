/*
 * server.cpp
 * FlexQL Database Server - Multi-Client TCP Server
 *
 * Accepts clients in a loop and handles each one in its own worker thread.
 * For each client: receives SQL queries, executes them, and sends back results.
 *
 * Usage: flexql-server.exe [port]
 *        Default port: 9000
 */

#include "../../include/network/network.h"
#include "../../include/query/query.h"
#include "../../include/parser/parser.h"
#include <iostream>
#include <string>
#include <thread>

/* Handle one connected client until they disconnect */
static void handleClient(SOCKET client_sock) {
    std::cout << "[server] Client connected\n";

    while (true) {
        std::string query = net_recv_msg(client_sock);
        if (query.empty()) break; /* client disconnected */

        std::string upper = toUpper(trim(query));

        /* Handle .exit command */
        if (upper == ".EXIT") {
            net_send_msg(client_sock, "OK: Goodbye\n");
            break;
        }

        /* Execute the SQL and send back the result */
        std::string result = executeSQL(query);
        net_send_msg(client_sock, result);
    }

    closesocket(client_sock);
    std::cout << "[server] Client disconnected\n";
}

int main(int argc, char *argv[]) {
    int port = 9000;
    if (argc > 1) port = atoi(argv[1]);

    /* Initialize Winsock */
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::cerr << "ERROR: WSAStartup failed\n";
        return 1;
    }

    /* Create server socket */
    SOCKET server_sock = socket(AF_INET, SOCK_STREAM, 0);
    if (server_sock == INVALID_SOCKET) {
        std::cerr << "ERROR: socket() failed\n";
        WSACleanup();
        return 1;
    }

    /* Allow port reuse */
    int opt = 1;
    setsockopt(server_sock, SOL_SOCKET, SO_REUSEADDR, (char *)&opt, sizeof(opt));

    /* Bind to port */
    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port        = htons((u_short)port);

    if (bind(server_sock, (sockaddr *)&addr, sizeof(addr)) == SOCKET_ERROR) {
        std::cerr << "ERROR: bind() failed on port " << port << "\n";
        std::cerr << "Is another program already using port " << port << "?\n";
        closesocket(server_sock);
        WSACleanup();
        return 1;
    }

    if (listen(server_sock, SOMAXCONN) == SOCKET_ERROR) {
        std::cerr << "ERROR: listen() failed\n";
        closesocket(server_sock);
        WSACleanup();
        return 1;
    }

    std::cout << "================================================\n";
    std::cout << "  FlexQL Server started on port " << port << "\n";
    std::cout << "  Waiting for connections...\n";
    std::cout << "  Press Ctrl+C to stop\n";
    std::cout << "================================================\n";

    /* Multi-client: each accepted client is handled by a worker thread */
    while (true) {
        SOCKET client_sock = accept(server_sock, nullptr, nullptr);
        if (client_sock == INVALID_SOCKET) continue;
        std::thread client_thread(handleClient, client_sock);
        client_thread.detach();
    }

    closesocket(server_sock);
    WSACleanup();
    return 0;
}
