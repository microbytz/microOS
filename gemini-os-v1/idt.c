#include "idt.h"
#include "pic.h"
#include "util.h"

idt_gate_t idt[IDT_ENTRIES] __attribute__((aligned(16)));
idt_register_t idt_reg __attribute__((aligned(16)));

extern void isr_default();
extern void irq0();
extern void irq1();
extern void irq12();
extern void isr128();
extern void isr0();  extern void isr1();  extern void isr2();  extern void isr3();
extern void isr4();  extern void isr5();  extern void isr6();  extern void isr7();
extern void isr8();  extern void isr9();  extern void isr10(); extern void isr11();
extern void isr12(); extern void isr13(); extern void isr14(); extern void isr15();
extern void isr16(); extern void isr17(); extern void isr18(); extern void isr19();
extern void isr20(); extern void isr21(); extern void isr22(); extern void isr23();
extern void isr24(); extern void isr25(); extern void isr26(); extern void isr27();
extern void isr28(); extern void isr29(); extern void isr30(); extern void isr31();

static void (*const isr_stub_table[32])(void) = {
    isr0,  isr1,  isr2,  isr3,  isr4,  isr5,  isr6,  isr7,
    isr8,  isr9,  isr10, isr11, isr12, isr13, isr14, isr15,
    isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23,
    isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31
};

void set_idt_gate(int n, uint32_t handler) {
    idt[n].low_offset = handler & 0xFFFF;
    idt[n].sel = KERNEL_CS;
    idt[n].always0 = 0;
    idt[n].flags = 0x8E; // 10001110 (Present, Ring 0, 32-bit Interrupt Gate)
    idt[n].high_offset = (handler >> 16) & 0xFFFF;
}

void set_idt() {
    idt_reg.base = (uint32_t)&idt;
    idt_reg.limit = IDT_ENTRIES * sizeof(idt_gate_t) - 1;
    
    // Remap PIC to 32-47
    pic_remap(32, 40);

    // Set all entries to default handler initially
    for (int i = 0; i < IDT_ENTRIES; i++) {
        set_idt_gate(i, (uint32_t)isr_default);
    }
    
    // Register all CPU exception vectors so faults reach isr_handler;
    // ring-3 faults are handled by killing the faulting process.
    for (int i = 0; i < 32; i++) {
        set_idt_gate(i, (uint32_t)isr_stub_table[i]);
    }
    set_idt_gate(128, (uint32_t)isr128); // Syscall int 0x80
    idt[128].flags = 0xEE; // Present, DPL=3 so ring-3 code may invoke it

    // Set IRQ handlers
    set_idt_gate(32, (uint32_t)irq0); // Timer
    set_idt_gate(33, (uint32_t)irq1); // Keyboard
    set_idt_gate(44, (uint32_t)irq12); // Mouse

    // Diagnostic: print IDT base and the resolved handler addresses for key vectors
    serial_write_string("IDT base=");
    serial_write_hex((uint32_t)&idt);
    serial_write_string("\r\n");
    for (int v = 32; v <= 44; v += (v==32?1: (v==33?11:1))) {
        if (v != 32 && v != 33 && v != 44) continue;
        uint32_t handler_addr = ((uint32_t)idt[v].high_offset << 16) | (uint32_t)idt[v].low_offset;
        serial_write_string("IDT[");
        serial_write_hex((uint32_t)v);
        serial_write_string("] handler=");
        serial_write_hex(handler_addr);
        serial_write_string(" sel=");
        serial_write_hex((uint32_t)idt[v].sel);
        serial_write_string(" flags=");
        serial_write_hex((uint32_t)idt[v].flags);
        serial_write_string("\r\n");
    }

    // Also print the address of the irq12 symbol as resolved by the linker
    serial_write_string("sym: irq12=");
    serial_write_hex((uint32_t)irq12);
    serial_write_string("\r\n");
    
    __asm__ volatile("lidt %0" : : "m" (idt_reg));
    
    // Do NOT enable interrupts here yet; the kernel will do it after full init.
}
