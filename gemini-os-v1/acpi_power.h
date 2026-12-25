#ifndef GEMINI_ACPI_POWER_H
#define GEMINI_ACPI_POWER_H
#include "paging.h"
#include "util.h"

// ACPI table discovery and fixed power controls for 32-bit PC firmware.
static uint16_t acpi_pm1a, acpi_pm1b;
static uint8_t acpi_sleep_a, acpi_sleep_b, acpi_reset_value;
static uint16_t acpi_reset_port;
static uint32_t acpi_read32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static int acpi_sum_ok(const uint8_t *p, uint32_t n) {
    uint8_t sum = 0;
    while (n--) sum += *p++;
    return sum == 0;
}
// A reserved supervisor-only window, reused while discovering tables at boot.
static const uint8_t *acpi_map_table(uint32_t phys, const char *signature) {
    const uint32_t window = 0xe0000000u;
    if (!phys || phys > 0xfffff000u) return 0;
    uint32_t offset = phys & 4095u, page = phys & ~4095u;
    uint32_t *pd = paging_get_kernel_directory();
    for (unsigned i = 0; i < 2; ++i) {
        if (page > 0xffffffffu - i * 4096u ||
            map_page_for_directory(pd, window + i * 4096, page + i * 4096, PAGE_RW | 0x18)) return 0;
    }
    paging_load_directory(pd);
    const uint8_t *p = (const uint8_t *)(window + offset);
    uint32_t len = acpi_read32(p + 4);
    if (memcmp(p, signature, 4) || len < 36 || len > 1024 * 1024 ||
        phys > 0xffffffffu - len) return 0;
    uint32_t pages = (offset + len + 4095) / 4096;
    for (uint32_t i = 2; i < pages; ++i)
        if (map_page_for_directory(pd, window + i * 4096, page + i * 4096, PAGE_RW | 0x18)) return 0;
    paging_load_directory(pd);
    return acpi_sum_ok(p, len) ? p : 0;
}
static int acpi_aml_integer(const uint8_t **ptr, const uint8_t *end, unsigned *value) {
    const uint8_t *p = *ptr;
    if (p >= end) return 0;
    unsigned op = *p++;
    if (op == 0 || op == 1) *value = op;
    else if (op == 0x0a && p < end) *value = *p++;
    else if (op == 0x0b && end - p >= 2) { *value = p[0] | (p[1] << 8); p += 2; }
    else return 0;
    *ptr = p; return 1;
}
static void acpi_init_power(void) {
    uint32_t ebda = (*(volatile uint16_t *)0x40e) << 4;
    const uint8_t *rsdp = 0;
    for (unsigned range = 0; range < 2 && !rsdp; ++range) {
        uint32_t start = range ? 0xe0000u : ebda;
        uint32_t stop = range ? 0x100000u : (ebda >= 0x400 && ebda < 0xa0000 ? ebda + 1024 : 0);
        if (!stop) continue;
        for (uint32_t a = (start + 15) & ~15u; a + 20 <= stop; a += 16) {
            const uint8_t *p = (const uint8_t *)a;
            if (!memcmp(p, "RSD PTR ", 8) && acpi_sum_ok(p, 20)) { rsdp = p; break; }
        }
    }
    if (!rsdp) return;
    const uint8_t *r = acpi_map_table(acpi_read32(rsdp + 16), "RSDT");
    if (!r) return;
    uint32_t len = acpi_read32(r + 4), fadt_phys = 0;
    // RSDT entries are bounded by the table size. Copy before remapping.
    uint32_t entries[64], count = 0;
    for (uint32_t i = 36; i + 4 <= len && count < 64; i += 4) entries[count++] = acpi_read32(r + i);
    for (uint32_t i = 0; i < count; ++i) {
        if (acpi_map_table(entries[i], "FACP")) { fadt_phys = entries[i]; break; }
    }
    if (!fadt_phys) return;
    const uint8_t *f = acpi_map_table(fadt_phys, "FACP");
    if (!f) return;
    len = acpi_read32(f + 4);
    if (len < 90 || f[89] < 2) return;
    uint32_t a = acpi_read32(f + 64), b = acpi_read32(f + 68), dsdt = acpi_read32(f + 40);
    if (!a || a > 0xffff || b > 0xffff) return;
    if (len >= 129 && (acpi_read32(f + 112) & (1u << 10)) &&
        f[116] == 1 && f[117] == 8 && f[118] == 0 && !acpi_read32(f + 124)) {
        uint32_t reset = acpi_read32(f + 120);
        if (reset && reset <= 0xffff) { acpi_reset_port = reset; acpi_reset_value = f[128]; }
    }
    const uint8_t *d = acpi_map_table(dsdt, "DSDT");
    if (!d) return;
    const uint8_t *end = d + acpi_read32(d + 4);
    for (const uint8_t *p = d + 36; p + 7 < end; ++p) {
        if (memcmp(p, "_S5_", 4) || p[4] != 0x12) continue;
        const uint8_t *q = p + 5;
        unsigned extra = *q >> 6;
        if ((uint32_t)(end - q) < extra + 2) continue;
        q += 1 + extra;
        if (*q++ < 2) continue;
        unsigned x, y;
        if (!acpi_aml_integer(&q, end, &x) || !acpi_aml_integer(&q, end, &y) || x > 7 || y > 7) continue;
        acpi_pm1a = a; acpi_pm1b = b; acpi_sleep_a = x; acpi_sleep_b = y;
        serial_write_string("ACPI: power controls ready\r\n");
        break;
    }
}
static int acpi_poweroff(void) {
    if (!acpi_pm1a) return 0;
    outw(acpi_pm1a, (inw(acpi_pm1a) & ~(7u << 10)) | (acpi_sleep_a << 10) | (1u << 13));
    if (acpi_pm1b) outw(acpi_pm1b, (inw(acpi_pm1b) & ~(7u << 10)) | (acpi_sleep_b << 10) | (1u << 13));
    return 1;
}
static void acpi_reset(void) {
    if (acpi_reset_port) outb(acpi_reset_port, acpi_reset_value);
}
#endif
