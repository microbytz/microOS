#include "isr.h"
#include "pic.h"
#include "util.h"
#include "process.h"
#include "signal.h"

extern uint8_t port_byte_in(uint16_t port);
extern void port_byte_out(uint16_t port, uint8_t data);

isr_t interrupt_handlers[256];

// Lightweight tracker: last IRQ number observed. Avoids serial I/O inside IRQs.
volatile uint8_t last_irq_no = 0;
// Per-IRQ counters for diagnostics (incremented in irq_handler).
volatile uint32_t irq_counts[256] = {0};

extern void vga_print_string(const char* s);
extern void vga_print_char(char c);
extern void port_byte_out(uint16_t port, uint8_t data);

void register_interrupt_handler(uint8_t n, isr_t handler) {
    interrupt_handlers[n] = handler;
}

uint32_t isr_handler(registers_t* r) {
    serial_write_string("ISR Exception: ");
    serial_write_hex(r->int_no);
    serial_write_hex(r->err_code);
    serial_write_string(" EIP=");
    serial_write_hex(r->eip);
    serial_write_string("\r\n");

    if (r->int_no == 14) {
        uint32_t cr2;
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        serial_write_string("Page Fault CR2=");
        serial_write_hex(cr2);
        serial_write_string("\r\n");
        // Decode CR2 through the CURRENT cr3 so a kernel fault shows exactly
        // which paging-structure level is missing/stale.
        uint32_t cr3;
        __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
        uint32_t* pd = (uint32_t*)cr3;
        uint32_t pde = pd[cr2 >> 22];
        serial_write_string("PF-dec: cr3=");
        serial_write_hex(cr3);
        serial_write_string(" pde=");
        serial_write_hex(pde);
        if (pde & 1) {
            uint32_t* pt = (uint32_t*)(pde & 0xFFFFF000);
            serial_write_string(" pte=");
            serial_write_hex(pt[(cr2 >> 12) & 1023]);
        }
        serial_write_string("\r\n");
    }

    // Kernel-mode faults wedge the boot with zero context — walk the ebp
    // frame chain so the serial log carries a call stack. Validated against
    // the kernel's low-memory flat image; stops at the first insane frame.
    if ((r->cs & 3) == 0) {
        uint32_t ebp = r->ebp;
        serial_write_string("ISR: kernel-fault stack");
        for (int f = 0; f < 8; f++) {
            if (ebp < 0x100000 || ebp > 0x0FFFFF00 || (ebp & 3)) break;
            uint32_t* fr = (uint32_t*)ebp;
            uint32_t ret = fr[1];
            if (ret < 0x200000 || ret > 0x600000) break;
            serial_write_string(" ");
            serial_write_hex(ret);
            ebp = fr[0];
        }
        serial_write_string("\r\n");
    }

    // Faults raised while running ring-3 code kill the offending process
    // instead of freezing the whole OS.
    if ((r->cs & 3) == 3) {
        process_t* cp = process_get_current();
        // Map the CPU exception to a POSIX signal; if the process caught
        // it, resume into its handler instead of killing.
        int sig = SIGSEGV;
        switch (r->int_no) {
            case 0: case 16: case 19: sig = SIGFPE; break;
            case 3: sig = SIGTRAP; break;
            case 6: sig = SIGILL; break;
            case 10: case 17: sig = SIGBUS; break;
            case 8: sig = 0; break;    // double fault — never deliverable
            default: sig = SIGSEGV; break;
        }
        if (sig) {
            extern uint32_t signal_fault_addr, signal_fault_err;
            if (r->int_no == 14) {
                uint32_t cr2;
                __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
                signal_fault_addr = cr2;
            } else {
                signal_fault_addr = r->eip;
            }
            signal_fault_err = r->err_code;
            if (signal_fault_deliver(r, sig)) return (uint32_t)r;
        }
        // posix wait contract: encode the fatal signal for the reaping
        // parent (bit 30 | signo) instead of leaving exit_code at -1,
        // which waitpid misread as an error and killed shells with.
        // Keep a searchable record of unhandled user faults in the kernel log.
        uint32_t fault_addr = r->eip;
        if (r->int_no == 14) __asm__ volatile("mov %%cr2, %0" : "=r"(fault_addr));
        serial_write_string("CRASH: pid=");
        serial_write_hex(cp ? cp->pid : 0);
        serial_write_string(" name=");
        serial_write_string(cp ? cp->name : "?");
        serial_write_string(" vector=");
        serial_write_hex(r->int_no);
        serial_write_string(" eip=");
        serial_write_hex(r->eip);
        serial_write_string(" addr=");
        serial_write_hex(fault_addr);
        serial_write_string(" error=");
        serial_write_hex(r->err_code);
        serial_write_string(" error=");
        serial_write_hex(r->err_code);
        serial_write_string(" signal=");
        serial_write_hex((uint32_t)(sig ? sig : SIGSEGV));
        serial_write_string("\r\n");
        if (cp && cp->is_user) cp->exit_code = (int32_t)(0x40000000u | (uint32_t)(sig ? sig : SIGSEGV));
        serial_write_string("ISR: killing faulting user process pid=");
        serial_write_hex(cp ? cp->pid : 0xFFFFFFFF);
        serial_write_string(" name=");
        serial_write_string(cp ? cp->name : "?");
        serial_write_string(" state=");
        serial_write_hex(cp ? cp->state : 0xFF);
        serial_write_string("\r\n");
        process_kill_current();
        return process_switch(r);
    }

    if (interrupt_handlers[r->int_no] != 0) {
        isr_t handler = interrupt_handlers[r->int_no];
        handler(r);
    } else {
        vga_print_string("Unhandled Exception: ");
        vga_print_string("\n");
        // Freeze to avoid reboot loop
        __asm__ volatile("cli");
        while(1) { __asm__ volatile("hlt"); }
    }
    return (uint32_t)r;
}

uint32_t irq_handler(registers_t* r) {
    // Record the IRQ number quickly for diagnostics (no serial I/O here).
    last_irq_no = (uint8_t)r->int_no;
    // Increment per-IRQ counter so the kernel can detect rare deliveries.
    irq_counts[r->int_no]++;
    // Spurious IRQ check
    if (r->int_no == 39) { // IRQ 7
        uint8_t isr = port_byte_in(0x20);
        if (!(isr & 0x80)) return (uint32_t)r; // Spurious
    }
    if (r->int_no == 47) { // IRQ 15
        uint8_t isr = port_byte_in(0xA0);
        if (!(isr & 0x80)) {
            port_byte_out(0x20, 0x20); // Master EOI anyway
            return (uint32_t)r;
        }
    }

    // Send EOI to PICs
    if (r->int_no >= 40) {
        port_byte_out(0xA0, 0x20); // Slave
    }
    port_byte_out(0x20, 0x20); // Master

    if (interrupt_handlers[r->int_no] != 0) {
        isr_t handler = interrupt_handlers[r->int_no];
        handler(r);
    }

    // Preemption: on a timer tick that interrupted ring-3 code, switch to
    // the next ready process. We never preempt kernel-mode contexts (cs
    // without RPL3) — a process inside a syscall, or the main loop, finishes
    // its work and yields voluntarily. This keeps the kernel non-reentrant
    // while guaranteeing a stuck user app cannot freeze the OS.
    if (r->int_no == 32 && (r->cs & 3) == 3) {
        // Deliver any signal pending on the process being resumed into —
        // this is how Ctrl+C reaches a busy-loop app that never syscalls.
        return signal_on_return((registers_t*)process_switch(r));
    }
    return (uint32_t)r;
}
