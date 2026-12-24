#ifndef GEMINI_HOSTMOCK_H
#define GEMINI_HOSTMOCK_H

// Host-side syscall mock used when GEMKIT_HOST is defined. The mock is a
// conformance instrument, not an emulator: it implements the documented ABI
// closely enough to test SDK callers, argument packing, events, files, pipes,
// and basic socket state machines without booting QEMU.

#include <stdint.h>
#include "abi.h"

typedef struct {
    uint32_t number;
    uint32_t a1, a2, a3, a4, a5;
    int32_t result;
} gk_host_syscall_t;

uint32_t gk_host_syscall0(uint32_t num);
uint32_t gk_host_syscall5(uint32_t num, uint32_t a1, uint32_t a2,
                          uint32_t a3, uint32_t a4, uint32_t a5);

// The hardware ABI is 32-bit. On a 64-bit host these helpers register real
// host pointers and exchange small synthetic tokens through the 32-bit ABI.
uint32_t gk_host_ptr32(const void* ptr);
void* gk_host_ptr(uint32_t token);

void gk_host_reset(void);
void gk_host_trace_clear(void);
uint32_t gk_host_trace_count(void);
int gk_host_trace_get(uint32_t index, gk_host_syscall_t* out);

void gk_host_set_ticks(uint32_t ticks);
void gk_host_advance_ticks(uint32_t ticks);

int gk_host_push_event(int32_t window, uint32_t type,
                       int32_t d0, int32_t d1, int32_t d2);

void gk_host_net_set_connect_result(int32_t result);
int gk_host_net_feed(int32_t fd, const void* data, uint32_t len);
uint32_t gk_host_net_last_send_len(void);
uint32_t gk_host_net_last_send(const void** data);

#endif
