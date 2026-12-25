#ifndef GEMINI_STORAGE_PCI_H
#define GEMINI_STORAGE_PCI_H
// Polling, single-command PCI storage. Included by ata.c.
#include "pci.h"
#include "paging.h"
#include "pmm.h"
#include "util.h"

#define STORAGE_POLL_LIMIT 10000000u
static int storage_map_bar(uint8_t b, uint8_t s, uint8_t f, uint8_t bar,
                           uint32_t bytes, volatile uint32_t **out) {
    uint32_t lo = pci_read_config32(b, s, f, 0x10 + 4 * bar);
    if (!lo || lo == 0xffffffffu || (lo & 1)) return -1;
    if ((lo & 6) == 4 && (bar >= 5 || pci_read_config32(b, s, f, 0x14 + 4 * bar))) return -1;
    uint32_t base = lo & ~15u;
    if (!base || base > 0xffffffffu - bytes) return -1;
    uint32_t start = base & ~4095u, end = (base + bytes + 4095u) & ~4095u;
    if (end <= start || start < 0x10000000u || (start >= 0x08000000u && start < 0x08c00000u)) return -1;
    uint32_t *pd = paging_get_kernel_directory();
    for (uint32_t p = start; p < end; p += 4096)
        if (map_page_for_directory(pd, p, p, PAGE_RW | 0x18) != 0) return -1;
    paging_load_directory(pd);
    uint16_t cmd = pci_read_config16(b, s, f, 4);
    pci_write_config16(b, s, f, 4, cmd | 6); // memory and bus mastering
    *out = (volatile uint32_t *)base;
    return 0;
}
static int storage_find_class(uint32_t class_code, uint8_t *bus, uint8_t *slot, uint8_t *fn) {
    for (unsigned b = 0; b < 256; ++b) for (unsigned s = 0; s < 32; ++s) {
        if (pci_read_config16(b, s, 0, 0) == 0xffff) continue;
        unsigned nf = (pci_read_config8(b, s, 0, 0x0e) & 0x80) ? 8 : 1;
        for (unsigned f = 0; f < nf; ++f) {
            if (pci_read_config16(b, s, f, 0) == 0xffff) continue;
            if ((pci_read_config32(b, s, f, 8) >> 8) == class_code) {
                *bus = b; *slot = s; *fn = f; return 0;
            }
        }
    }
    return -1;
}
static void storage_barrier(void) { __asm__ volatile("" ::: "memory"); }
static int storage_wait_clear(volatile uint32_t *reg, uint32_t mask) {
    for (uint32_t n = 0; n < STORAGE_POLL_LIMIT; ++n) if (!(*reg & mask)) return 0;
    return -1;
}

static volatile uint32_t *ahci_port;
static uint8_t *ahci_mem, *ahci_buf;
static uint64_t ahci_sectors, nvme_sectors;
static int ahci_command(uint8_t command, uint32_t lba, void *buf, int write) {
    if (!ahci_port || storage_wait_clear(ahci_port + 8, 0x88) != 0 ||
        storage_wait_clear(ahci_port + 14, 1) != 0) return -1;
    if ((command == 0x25 || command == 0x35) && (uint64_t)lba >= ahci_sectors) return -1;
    uint32_t *header = (uint32_t *)ahci_mem;
    uint8_t *table = ahci_mem + 1280;
    memset(header, 0, 32); memset(table, 0, 144);
    header[0] = 5u | (write ? 0x40u : 0) | (buf ? 1u << 16 : 0);
    header[2] = (uint32_t)table;
    table[0] = 0x27; table[1] = 0x80; table[2] = command;
    table[4] = lba; table[5] = lba >> 8; table[6] = lba >> 16; table[7] = 0x40;
    table[8] = lba >> 24;
    if (buf) {
        table[12] = 1;
        uint32_t *prdt = (uint32_t *)(table + 128);
        prdt[0] = (uint32_t)ahci_buf; prdt[3] = 511;
        if (write) memcpy(ahci_buf, buf, 512);
    }
    ahci_port[4] = 0xffffffffu; // clear PxIS
    storage_barrier(); ahci_port[14] = 1; // PxCI
    if (storage_wait_clear(ahci_port + 14, 1) != 0 || (ahci_port[4] & (1u << 30))) return -1;
    storage_barrier();
    if (buf && !write) memcpy(buf, ahci_buf, 512);
    return 0;
}
static int ahci_init(void) {
    uint8_t b, s, f;
    volatile uint32_t *h;
    if (storage_find_class(0x010601, &b, &s, &f) ||
        storage_map_bar(b, s, f, 5, 0x1100, &h)) return -1;
    h[1] |= 1u << 31; // GHC.AE
    uint32_t ports = h[3];
    for (unsigned i = 0; i < 32; ++i) {
        if (!(ports & (1u << i))) continue;
        volatile uint32_t *p = h + 0x100 / 4 + i * 0x80 / 4;
        if ((p[10] & 0x0f0f) != 0x0103 || p[9] != 0x00000101u) continue;
        p[6] &= ~1u; // stop command engine
        if (storage_wait_clear(p + 6, 1u << 15)) continue;
        p[6] &= ~(1u << 4);
        if (storage_wait_clear(p + 6, 1u << 14)) continue;
        uint8_t *mem = pmm_alloc_page(), *buf = pmm_alloc_page();
        if (!mem || !buf) { if (mem) pmm_free_page(mem); if (buf) pmm_free_page(buf); return -1; }
        memset(mem, 0, 4096);
        p[0] = (uint32_t)mem; p[1] = 0;
        p[2] = (uint32_t)(mem + 1024); p[3] = 0;
        p[4] = p[12] = 0xffffffffu;
        p[6] |= 1u << 4; p[6] |= 1;
        ahci_port = p; ahci_mem = mem; ahci_buf = buf;
        uint16_t id[256];
        int bad = ahci_command(0xec, 0, id, 0) || (id[83] & 0xc400u) != 0x4400u;
        if (!bad && (id[106] & 0xd000u) == 0x5000u)
            bad = ((uint32_t)id[117] | ((uint32_t)id[118] << 16)) != 256;
        if (!bad) {
            ahci_sectors = (uint64_t)id[100] | ((uint64_t)id[101] << 16) |
                           ((uint64_t)id[102] << 32) | ((uint64_t)id[103] << 48);
            bad = !ahci_sectors;
        }
        if (bad) {
            p[6] &= ~1u;
            if (!storage_wait_clear(p + 6, 1u << 15)) {
                p[6] &= ~(1u << 4);
                if (!storage_wait_clear(p + 6, 1u << 14)) { pmm_free_page(mem); pmm_free_page(buf); }
            }
            ahci_port = 0; ahci_mem = 0; ahci_buf = 0;
            continue;
        }
        serial_write_string("Storage: AHCI ready\r\n");
        return 0;
    }
    return -1;
}

typedef struct { uint32_t dw[16]; } nvme_cmd_t;
typedef struct { uint32_t result, reserved, sq, status; } nvme_cqe_t;
typedef struct {
    nvme_cmd_t *sq;
    volatile nvme_cqe_t *cq;
    unsigned tail, head, phase, id;
} nvme_queue_t;
static volatile uint32_t *nvme_regs;
static uint8_t *nvme_buf;
static nvme_queue_t nvme_admin, nvme_io;
static unsigned nvme_stride;
static int nvme_submit(nvme_queue_t *q, nvme_cmd_t *cmd) {
    unsigned tail = q->tail;
    memcpy(q->sq + tail, cmd, sizeof(*cmd));
    storage_barrier();
    q->tail = (tail + 1) & 7;
    nvme_regs[(0x1000 + (2 * q->id) * nvme_stride) / 4] = q->tail;
    volatile nvme_cqe_t *c = q->cq + q->head;
    for (uint32_t i = 0; i < STORAGE_POLL_LIMIT; ++i) {
        uint32_t status = c->status;
        if (((status >> 16) & 1) == q->phase) {
            storage_barrier();
            unsigned err = (status >> 17) & 0x7fff;
            q->head = (q->head + 1) & 7;
            if (!q->head) q->phase ^= 1;
            nvme_regs[(0x1000 + (2 * q->id + 1) * nvme_stride) / 4] = q->head;
            return err ? -1 : 0;
        }
    }
    return -1;
}
static int nvme_wait_ready(int ready) {
    for (uint32_t i = 0; i < STORAGE_POLL_LIMIT; ++i) {
        uint32_t s = nvme_regs[7];
        if (s & 2) return -1;
        if ((s & 1) == (unsigned)ready) return 0;
    }
    return -1;
}
static int nvme_init(void) {
    uint8_t b, s, f;
    volatile uint32_t *r;
    if (storage_find_class(0x010802, &b, &s, &f) ||
        storage_map_bar(b, s, f, 0, 0x2000, &r)) return -1;
    nvme_regs = r;
    uint32_t caplo = r[0], caphi = r[1];
    if ((caplo & 0xffff) < 7 || ((caphi >> 16) & 15) != 0 || (caphi & 15) > 7) return -1;
    nvme_stride = 4u << (caphi & 15);
    if (0x1000 + 3 * nvme_stride + 4 > 0x2000) return -1;
    r[5] &= ~1u;
    if (nvme_wait_ready(0)) return -1;
    uint8_t *mem = pmm_alloc_pages(5);
    if (!mem) return -1;
    memset(mem, 0, 5 * 4096);
    nvme_admin = (nvme_queue_t){(nvme_cmd_t *)mem, (nvme_cqe_t *)(mem + 4096), 0, 0, 1, 0};
    nvme_io = (nvme_queue_t){(nvme_cmd_t *)(mem + 8192), (nvme_cqe_t *)(mem + 12288), 0, 0, 1, 1};
    nvme_buf = mem + 16384;
    r[9] = 7u | (7u << 16); // AQA
    r[10] = (uint32_t)nvme_admin.sq; r[11] = 0;
    r[12] = (uint32_t)nvme_admin.cq; r[13] = 0;
    r[5] = (6u << 16) | (4u << 20) | 1u;
    if (nvme_wait_ready(1)) return -1;
    nvme_cmd_t cmd = {{0}};
    cmd.dw[0] = 6; cmd.dw[1] = 1; cmd.dw[6] = (uint32_t)nvme_buf; // Identify namespace 1
    if (nvme_submit(&nvme_admin, &cmd)) return -1;
    unsigned format = nvme_buf[26] & 15;
    if (format > nvme_buf[25] || nvme_buf[128 + 4 * format + 2] != 9 ||
        nvme_buf[128 + 4 * format] || nvme_buf[128 + 4 * format + 1]) return -1;
    nvme_sectors = 0;
    for (unsigned i = 0; i < 8; ++i) nvme_sectors |= (uint64_t)nvme_buf[i] << (8 * i);
    if (!nvme_sectors) return -1;
    memset(&cmd, 0, sizeof(cmd));
    cmd.dw[0] = 5; cmd.dw[6] = (uint32_t)nvme_io.cq;
    cmd.dw[10] = (7u << 16) | 1u; cmd.dw[11] = 1;
    if (nvme_submit(&nvme_admin, &cmd)) return -1;
    memset(&cmd, 0, sizeof(cmd));
    cmd.dw[0] = 1; cmd.dw[6] = (uint32_t)nvme_io.sq;
    cmd.dw[10] = (7u << 16) | 1u; cmd.dw[11] = (1u << 16) | 1u;
    if (nvme_submit(&nvme_admin, &cmd)) return -1;
    serial_write_string("Storage: NVMe ready\r\n");
    return 0;
}
static int nvme_command(uint8_t op, uint32_t lba, void *buf, int write) {
    if ((op == 1 || op == 2) && (uint64_t)lba >= nvme_sectors) return -1;
    nvme_cmd_t cmd = {{0}};
    cmd.dw[0] = op; cmd.dw[1] = 1; cmd.dw[10] = lba;
    if (buf) {
        cmd.dw[6] = (uint32_t)nvme_buf;
        if (write) memcpy(nvme_buf, buf, 512);
    }
    int r = nvme_submit(&nvme_io, &cmd);
    if (!r && buf && !write) memcpy(buf, nvme_buf, 512);
    return r;
}
#endif
