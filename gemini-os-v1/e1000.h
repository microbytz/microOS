#ifndef GEMINI_E1000_H
#define GEMINI_E1000_H
#include "pci.h"
#include "paging.h"
#include "pmm.h"
#include "util.h"
// Intel 82540EM, polled legacy descriptor rings. One buffer per descriptor.
#define E1000_COUNT 32
typedef struct __attribute__((packed)) {
    uint32_t addr, addr_hi;
    uint16_t length, checksum;
    uint8_t status, errors;
    uint16_t special;
} e1000_rx_t;
typedef struct __attribute__((packed)) {
    uint32_t addr, addr_hi;
    uint16_t length;
    uint8_t cso, cmd, status, css;
    uint16_t special;
} e1000_tx_t;
static volatile uint32_t *e1000_mmio;
static volatile e1000_rx_t *e1000_rx;
static volatile e1000_tx_t *e1000_tx;
static uint8_t *e1000_rbuf, *e1000_tbuf, e1000_mac[6];
static unsigned e1000_ri, e1000_ti;
static int e1000_ready;
static uint32_t e1000_read(unsigned reg) { return e1000_mmio[reg / 4]; }
static void e1000_write(unsigned reg, uint32_t value) {
    e1000_mmio[reg / 4] = value;
    __asm__ volatile("" ::: "memory");
}
static int e1000_init(void) {
    uint8_t b, s, f;
    if (pci_find_device(0x8086, 0x100e, &b, &s, &f)) return -1;
    uint32_t bar = pci_read_config32(b, s, f, 0x10);
    if (!bar || bar == 0xffffffffu || (bar & 7)) return -1;
    uint32_t base = bar & ~15u;
    if (base < 0x10000000u || base > 0xffff9fffu) return -1;
    uint32_t *pd = paging_get_kernel_directory();
    for (uint32_t p = base & ~4095u; p < base + 0x6000; p += 4096)
        if (map_page_for_directory(pd, p, p, PAGE_RW | 0x18)) return -1;
    paging_load_directory(pd);
    pci_write_config16(b, s, f, 4, pci_read_config16(b, s, f, 4) | 6);
    e1000_mmio = (volatile uint32_t *)base;
    e1000_write(0xd8, 0xffffffffu); // mask interrupts
    e1000_write(0x0000, e1000_read(0x0000) | (1u << 26));
    unsigned n;
    for (n = 0; n < 1000000 && (e1000_read(0) & (1u << 26)); ++n) {}
    if (n == 1000000) return -1;
    e1000_write(0xd8, 0xffffffffu); (void)e1000_read(0xc0);
    e1000_write(0, e1000_read(0) | (1u << 6)); // set link up
    uint32_t lo = e1000_read(0x5400), hi = e1000_read(0x5404);
    if (!(hi & (1u << 31))) return -1;
    for (n = 0; n < 4; ++n) e1000_mac[n] = lo >> (8 * n);
    e1000_mac[4] = hi; e1000_mac[5] = hi >> 8;
    uint8_t *rings = pmm_alloc_pages(2);
    e1000_rbuf = pmm_alloc_pages(E1000_COUNT / 2);
    e1000_tbuf = pmm_alloc_pages(E1000_COUNT / 2);
    if (!rings || !e1000_rbuf || !e1000_tbuf) {
        if (rings) pmm_free_pages(rings, 2);
        if (e1000_rbuf) pmm_free_pages(e1000_rbuf, E1000_COUNT / 2);
        if (e1000_tbuf) pmm_free_pages(e1000_tbuf, E1000_COUNT / 2);
        return -1;
    }
    memset(rings, 0, 8192);
    e1000_rx = (volatile e1000_rx_t *)rings;
    e1000_tx = (volatile e1000_tx_t *)(rings + 4096);
    for (n = 0; n < E1000_COUNT; ++n) {
        e1000_rx[n].addr = (uint32_t)(e1000_rbuf + n * 2048);
        e1000_tx[n].addr = (uint32_t)(e1000_tbuf + n * 2048);
        e1000_tx[n].status = 1;
    }
    e1000_write(0x2800, (uint32_t)e1000_rx); e1000_write(0x2804, 0);
    e1000_write(0x2808, E1000_COUNT * 16); e1000_write(0x2810, 0);
    e1000_write(0x2818, E1000_COUNT - 1);
    e1000_write(0x3800, (uint32_t)e1000_tx); e1000_write(0x3804, 0);
    e1000_write(0x3808, E1000_COUNT * 16); e1000_write(0x3810, 0);
    e1000_write(0x3818, 0);
    e1000_write(0x410, 10); // inter-packet gap
    e1000_write(0x400, (1u << 1) | (1u << 3) | (0x10u << 4) | (0x40u << 12));
    e1000_write(0x100, (1u << 1) | (1u << 15) | (1u << 26));
    e1000_ri = e1000_ti = 0; e1000_ready = 1;
    serial_write_string("e1000: initialization complete\r\n");
    return 0;
}
static void e1000_send(const uint8_t *data, uint16_t len) {
    if (!e1000_ready || !data || !len || len > 2048) return;
    unsigned i = e1000_ti;
    if (!(e1000_tx[i].status & 1)) return;
    memcpy(e1000_tbuf + i * 2048, data, len);
    e1000_tx[i].length = len; e1000_tx[i].cmd = 0x0b;
    e1000_tx[i].status = 0;
    __asm__ volatile("" ::: "memory");
    e1000_ti = (i + 1) % E1000_COUNT;
    e1000_write(0x3818, e1000_ti);
}
static int e1000_receive(uint8_t *data, uint16_t cap) {
    if (!e1000_ready || !data) return 0;
    unsigned i = e1000_ri;
    if (!(e1000_rx[i].status & 1)) return 0;
    unsigned len = e1000_rx[i].length;
    int good = (e1000_rx[i].status & 2) && !e1000_rx[i].errors && len <= 2048 && len <= cap;
    if (good) memcpy(data, e1000_rbuf + i * 2048, len);
    e1000_rx[i].status = 0;
    __asm__ volatile("" ::: "memory");
    e1000_write(0x2818, i);
    e1000_ri = (i + 1) % E1000_COUNT;
    return good ? (int)len : 0;
}
#endif
