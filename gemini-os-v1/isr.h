#ifndef ISR_H
#define ISR_H

#include <stdint.h>

typedef struct {
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax; // Pushed by pusha.
    uint32_t int_no, err_code;                       // Added by interrupt stub.
    uint32_t eip, cs, eflags;                        // Pushed by the processor automatically.
    // When an interrupt/trap transitions from user->kernel the processor
    // pushes the user stack pointer and SS. Expose them so handlers can
    // observe the user stack when necessary.
    uint32_t useresp, ss;
} registers_t;

typedef void (*isr_t)(registers_t*);

void register_interrupt_handler(uint8_t n, isr_t handler);
// Both return the stack pointer the interrupt epilogue should resume on
// (the incoming frame, or a different process's saved frame after a switch).
uint32_t isr_handler(registers_t* r);
uint32_t irq_handler(registers_t* r);

// Last IRQ number observed (updated in irq_handler). Useful for low-cost diagnostics.
extern volatile uint8_t last_irq_no;
extern volatile uint32_t irq_counts[256];

#endif
