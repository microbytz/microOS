#ifndef GEMINI_NETWORK_H
#define GEMINI_NETWORK_H

#include "files.h"

#define GK_AF_INET 2u
#define GK_SOCK_STREAM 1u
#define GK_SOCK_DGRAM 2u
#define GK_EAGAIN GK_ERR_AGAIN

// IPv4 address and port fields use network byte order.
typedef struct {
    uint16_t family;
    uint16_t port;
    uint32_t address;
    uint8_t reserved[8];
} gk_sockaddr_in;

static inline uint16_t gk_htons(uint16_t x) {
    return (uint16_t)((x << 8) | (x >> 8));
}
static inline uint32_t gk_htonl(uint32_t x) {
    return ((x & 0xffu) << 24) | ((x & 0xff00u) << 8) |
           ((x >> 8) & 0xff00u) | ((x >> 24) & 0xffu);
}
// Supply the address as a host-order value, for example 0x7f000001.
static inline gk_sockaddr_in gk_ipv4(uint32_t address, uint16_t port) {
    gk_sockaddr_in sa = {GK_AF_INET, gk_htons(port), gk_htonl(address), {0}};
    return sa;
}
static inline int32_t gk_socket(uint32_t type) {
    return (int32_t)gk_syscall2(GK_SYS_SOCK_SOCKET, GK_AF_INET, type);
}
// Connect and DNS can return -GK_EAGAIN while the operation is pending.
static inline int32_t gk_connect(int32_t fd, const gk_sockaddr_in* address) {
    return (int32_t)gk_syscall2(GK_SYS_SOCK_CONNECT, (uint32_t)fd, GK_PTR32(address));
}
static inline int32_t gk_send(int32_t fd, const void* buf, uint32_t size) {
    return (int32_t)gk_syscall5(GK_SYS_SOCK_SEND, (uint32_t)fd, GK_PTR32(buf), size, 0, 0);
}
static inline int32_t gk_recv(int32_t fd, void* buf, uint32_t size) {
    return (int32_t)gk_syscall5(GK_SYS_SOCK_RECV, (uint32_t)fd, GK_PTR32(buf), size, 0, 0);
}
// The resolved address is returned in host byte order.
static inline int32_t gk_resolve(const char* name, uint32_t* address) {
    return (int32_t)gk_syscall2(GK_SYS_SOCK_DNS, GK_PTR32(name), GK_PTR32(address));
}

#endif
