#include "../../include/network/network.h"
#include <cstdint>

int net_send_all(SOCKET sock, const char *buf, int len) {
    int total = 0;
    while (total < len) {
        int sent = send(sock, buf + total, len - total, 0);
        if (sent == SOCKET_ERROR) return -1;
        total += sent;
    }
    return total;
}

int net_recv_all(SOCKET sock, char *buf, int len) {
    int total = 0;
    while (total < len) {
        int r = recv(sock, buf + total, len - total, 0);
        if (r <= 0) return r;
        total += r;
    }
    return total;
}

int net_send_msg(SOCKET sock, const std::string &msg) {
    uint32_t net_len = htonl((uint32_t)msg.size());
    if (net_send_all(sock, (char *)&net_len, 4) < 0) return -1;
    if (msg.empty()) return 0;
    return net_send_all(sock, msg.c_str(), (int)msg.size());
}

std::string net_recv_msg(SOCKET sock) {
    uint32_t net_len = 0;
    if (net_recv_all(sock, (char *)&net_len, 4) <= 0) return "";
    uint32_t len = ntohl(net_len);
    if (len == 0) return "";
    if (len > 64 * 1024 * 1024) return ""; /* safety: max 64MB */
    std::string buf(len, '\0');
    if (net_recv_all(sock, &buf[0], (int)len) <= 0) return "";
    return buf;
}
