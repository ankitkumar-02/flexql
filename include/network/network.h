#ifndef NETWORK_H
#define NETWORK_H

#define _WIN32_WINNT 0x0601
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")

#include <string>

/* Send exactly 'len' bytes. Returns -1 on error. */
int net_send_all(SOCKET sock, const char *buf, int len);

/* Receive exactly 'len' bytes. Returns <= 0 on disconnect/error. */
int net_recv_all(SOCKET sock, char *buf, int len);

/* Send a length-prefixed message (4-byte big-endian length + data) */
int net_send_msg(SOCKET sock, const std::string &msg);

/* Receive a length-prefixed message. Returns "" on error. */
std::string net_recv_msg(SOCKET sock);

#endif /* NETWORK_H */
