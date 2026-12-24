#ifndef GEMINI_NETDIAG_H
#define GEMINI_NETDIAG_H
#include "network.h"

#define GK_NET_STATUS 0u
#define GK_NET_PING_START 1u
#define GK_NET_PING_STATUS 2u
#define GK_NET_PING_CANCEL 3u
#define GK_NET_DHCP_START 4u
#define GK_NET_DHCP_STATUS 5u
#define GK_NET_DHCP_STOP 6u
#define GK_NET_DHCP_ON 7u
#define GK_NET_DHCP_OFF 8u
#define GK_NET_DHCP_POLICY 9u
#define GK_DHCP_OFF 0
#define GK_DHCP_SELECTING 1
#define GK_DHCP_REQUESTING 2
#define GK_DHCP_BOUND 3
#define GK_NET_IDLE 0u
#define GK_NET_WAITING 1u
#define GK_NET_SUCCESS 2u
#define GK_NET_TIMEOUT 3u

// IP values use host order. Counters count Ethernet frames and bytes.
typedef struct {
    uint32_t ready, ip, gateway, dns, netmask;
    uint32_t rx_frames, tx_frames, rx_bytes, tx_bytes;
} gk_net_status_t;

typedef struct { uint32_t state, elapsed_ticks; } gk_ping_status_t;

static inline int32_t gk_net_status(gk_net_status_t* status) {
    return (int32_t)gk_syscall2(GK_SYS_NET_DIAG, GK_NET_STATUS, GK_PTR32(status));
}
static inline int32_t gk_ping_start(uint32_t address) {
    return (int32_t)gk_syscall2(GK_SYS_NET_DIAG, GK_NET_PING_START, address);
}
static inline int32_t gk_ping_status(gk_ping_status_t* status) {
    return (int32_t)gk_syscall2(GK_SYS_NET_DIAG, GK_NET_PING_STATUS, GK_PTR32(status));
}
static inline int32_t gk_ping_cancel(void) {
    return (int32_t)gk_syscall2(GK_SYS_NET_DIAG, GK_NET_PING_CANCEL, 0);
}
static inline int32_t gk_dhcp_start(void) {
    return (int32_t)gk_syscall2(GK_SYS_NET_DIAG, GK_NET_DHCP_START, 0);
}
static inline int32_t gk_dhcp_status(void) {
    return (int32_t)gk_syscall2(GK_SYS_NET_DIAG, GK_NET_DHCP_STATUS, 0);
}
static inline int32_t gk_dhcp_set_persistent(int enabled) {
    return (int32_t)gk_syscall2(GK_SYS_NET_DIAG, enabled ? GK_NET_DHCP_ON : GK_NET_DHCP_OFF, 0);
}
static inline int32_t gk_dhcp_policy(void) {
    return (int32_t)gk_syscall2(GK_SYS_NET_DIAG, GK_NET_DHCP_POLICY, 0);
}
static inline int32_t gk_dhcp_stop(void) {
    return (int32_t)gk_syscall2(GK_SYS_NET_DIAG, GK_NET_DHCP_STOP, 0);
}

#endif
