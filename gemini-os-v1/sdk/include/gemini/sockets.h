#ifndef GEMINI_SOCKETS_H
#define GEMINI_SOCKETS_H

#include "network.h"


// Return values follow the kernel's negative errno convention. A UDP
// socket must be bound to a nonzero port before sending or receiving.
static inline int32_t gk_bind(int32_t fd, const gk_sockaddr_in* address) {
    return (int32_t)gk_syscall2(GK_SYS_SOCK_BIND, (uint32_t)fd, GK_PTR32(address));
}
static inline int32_t gk_listen(int32_t fd, uint32_t backlog) {
    return (int32_t)gk_syscall2(GK_SYS_SOCK_LISTEN, (uint32_t)fd, backlog);
}
// Returns a new descriptor or -GK_EAGAIN when no connection is pending.
static inline int32_t gk_accept(int32_t fd) {
    return (int32_t)gk_syscall1(GK_SYS_SOCK_ACCEPT, (uint32_t)fd);
}
static inline int32_t gk_sendto(int32_t fd, const void* buf, uint32_t size,
                                const gk_sockaddr_in* address) {
    return (int32_t)gk_syscall5(GK_SYS_SOCK_SENDTO, (uint32_t)fd, GK_PTR32(buf),
                               size, GK_PTR32(address), 0);
}
static inline int32_t gk_recvfrom(int32_t fd, void* buf, uint32_t size,
                                  gk_sockaddr_in* address) {
    return (int32_t)gk_syscall5(GK_SYS_SOCK_RECVFROM, (uint32_t)fd, GK_PTR32(buf),
                               size, GK_PTR32(address), 0);
}
static inline int32_t gk_socket_name(int32_t fd, int peer, gk_sockaddr_in* address) {
    return (int32_t)gk_syscall5(GK_SYS_SOCK_GETNAME, (uint32_t)fd, (uint32_t)(peer != 0),
                               GK_PTR32(address), 0, 0);
}
// The current kernel implements full connection shutdown.
static inline int32_t gk_shutdown(int32_t fd) {
    return (int32_t)gk_syscall2(GK_SYS_SOCK_SHUTDOWN, (uint32_t)fd, 2);
}
// Masks contain one bit per descriptor. Either pointer may be NULL.
static inline int32_t gk_socket_select(uint32_t nfds, uint32_t* read_mask, uint32_t* write_mask) {
    return (int32_t)gk_syscall5(GK_SYS_SOCK_SELECT, nfds, GK_PTR32(read_mask),
                               GK_PTR32(write_mask), 0, 0);
}
// Connect TCP first, then retry with the same hostname while -GK_EAGAIN.
// TLS uses a shared kernel session; -16 means it is currently busy.
static inline int32_t gk_tls_connect(int32_t fd, const char* hostname) {
    return (int32_t)gk_syscall2(GK_SYS_SOCK_TLS_CONNECT, (uint32_t)fd, GK_PTR32(hostname));
}

#endif
