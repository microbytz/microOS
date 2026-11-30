#ifndef TSS_H
#define TSS_H

#include <stdint.h>

// Install the kernel-side GDT (which adds a TSS descriptor) and load TR.
// Must run once before any ring-3 process can execute, since ring-3 -> ring-0
// transitions read esp0/ss0 from the TSS.
void tss_init(void);

// Update the ring-0 stack the CPU switches to on ring-3 traps/syscalls.
void tss_set_kernel_stack(uint32_t esp0);

// GDT slot 7 (selector 0x3B): the per-process Linux TLS descriptor installed
// by set_thread_area and refreshed on every context switch.
void gdt_set_tls(int present, uint32_t base, uint32_t limit);

#endif
