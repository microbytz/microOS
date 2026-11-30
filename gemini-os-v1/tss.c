#include "tss.h"
#include "util.h"
#include "pmm.h"

// 32-bit TSS. Only esp0/ss0 are used (for ring-3 -> ring-0 transitions);
// we do not use hardware task switching.
typedef struct {
    uint32_t prev_tss;
    uint32_t esp0;
    uint32_t ss0;
    uint32_t esp1;
    uint32_t ss1;
    uint32_t esp2;
    uint32_t ss2;
    uint32_t cr3;
    uint32_t eip;
    uint32_t eflags;
    uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
    uint32_t es, cs, ss, ds, fs, gs;
    uint32_t ldt;
    uint16_t trap;
    uint16_t iomap_base;
} tss_t;

// The boot GDT lives in stage2's memory and cannot be extended safely at
// runtime, so we install a fresh kernel-side GDT with identical segment
// descriptors plus a TSS descriptor at index 6 (selector 0x30).
#define KERNEL_GDT_TSS_SEL 0x30

// GDT slot 7 (selector 0x3B) is the per-process Linux TLS descriptor used by
// set_thread_area; it is rewritten on every context switch to a Linux
// process so musl/uClibc %gs resolves to that process's TLS block.
static uint64_t kernel_gdt[8];
static tss_t kernel_tss;

static uint64_t gdt_encode(uint32_t base, uint32_t limit, uint8_t access, uint8_t flags) {
    return ((uint64_t)(limit & 0xFFFF))
         | ((uint64_t)(base & 0xFFFFFF) << 16)
         | ((uint64_t)access << 40)
         | ((uint64_t)((limit >> 16) & 0xF) << 48)
         | ((uint64_t)(flags & 0xF) << 52)
         | ((uint64_t)((base >> 24) & 0xFF) << 56);
}

void tss_init(void) {
    memset(&kernel_tss, 0, sizeof(kernel_tss));
    kernel_tss.ss0 = 0x10;              // kernel data segment
    kernel_tss.iomap_base = sizeof(kernel_tss);  // no I/O bitmap; ring-3 port I/O faults

    // Initial esp0 is only a fallback; process_switch sets it per user process.
    kernel_tss.esp0 = (uint32_t)pmm_alloc_page() + PAGE_SIZE;

    kernel_gdt[0] = 0;
    kernel_gdt[1] = gdt_encode(0, 0xFFFFF, 0x9A, 0xC);   // 0x08 kernel code
    kernel_gdt[2] = gdt_encode(0, 0xFFFFF, 0x92, 0xC);   // 0x10 kernel data
    kernel_gdt[3] = gdt_encode(0, 0xFFFFF, 0xFA, 0xC);   // 0x18 user code (DPL 3)
    kernel_gdt[4] = gdt_encode(0, 0xFFFFF, 0xF2, 0xC);   // 0x20 user data (DPL 3)
    kernel_gdt[5] = gdt_encode(0, 0xFFFF, 0x9A, 0x0);    // 0x28 16-bit code (boot legacy)
    kernel_gdt[6] = gdt_encode((uint32_t)&kernel_tss, sizeof(kernel_tss) - 1, 0x89, 0x0);
    kernel_gdt[7] = gdt_encode(0, 0xFFFFF, 0xF2, 0xC);   // 0x38 TLS placeholder (flat user data)

    struct {
        uint16_t limit;
        uint32_t base;
    } __attribute__((packed)) gdtr;
    gdtr.limit = sizeof(kernel_gdt) - 1;
    gdtr.base = (uint32_t)kernel_gdt;

    __asm__ volatile("lgdt %0" : : "m"(gdtr));
    __asm__ volatile("ltr %%ax" : : "a"((uint16_t)KERNEL_GDT_TSS_SEL));

    serial_write_string("TSS: installed (sel 0x30, esp0=");
    serial_write_hex(kernel_tss.esp0);
    serial_write_string(")\r\n");
}

void tss_set_kernel_stack(uint32_t esp0) {
    kernel_tss.esp0 = esp0;
}

// Load GDT[7] (selector 0x3B) with the calling process's TLS descriptor.
// Processes without TLS get the flat user-data placeholder so a stale
// descriptor can never leak %gs mappings across context switches.
void gdt_set_tls(int present, uint32_t base, uint32_t limit) {
    if (!present) {
        kernel_gdt[7] = gdt_encode(0, 0xFFFFF, 0xF2, 0xC);
    } else {
        kernel_gdt[7] = gdt_encode(base, limit, 0xF2, 0xC);
    }
}
