#include "pic.h"
#include <stdint.h>
#include "util.h"

// PIC ports
#define PIC1_COMMAND 0x20
#define PIC1_DATA    0x21
#define PIC2_COMMAND 0xA0
#define PIC2_DATA    0xA1

// Initialization command words
#define ICW1_INIT    0x10
#define ICW1_ICW4    0x01
#define ICW4_8086    0x01

extern void port_byte_out(uint16_t port, uint8_t data);
extern uint8_t port_byte_in(uint16_t port);

void pic_remap(int offset1, int offset2) {
    // Mask all interrupts initially
    port_byte_out(PIC1_DATA, 0xFF);
    port_byte_out(PIC2_DATA, 0xFF);

    // Start initialization sequence (in cascade mode)
    port_byte_out(PIC1_COMMAND, ICW1_INIT | ICW1_ICW4);
    { volatile int i = 0; while(i++ < 100); }
    port_byte_out(PIC2_COMMAND, ICW1_INIT | ICW1_ICW4);
    { volatile int i = 0; while(i++ < 100); }

    // ICW2: Vector offset
    port_byte_out(PIC1_DATA, offset1);
    { volatile int i = 0; while(i++ < 100); }
    port_byte_out(PIC2_DATA, offset2);
    { volatile int i = 0; while(i++ < 100); }

    // ICW3: Cascade identity
    port_byte_out(PIC1_DATA, 4);
    { volatile int i = 0; while(i++ < 100); }
    port_byte_out(PIC2_DATA, 2);
    { volatile int i = 0; while(i++ < 100); }

    // ICW4: 8086 mode
    port_byte_out(PIC1_DATA, ICW4_8086);
    { volatile int i = 0; while(i++ < 100); }
    port_byte_out(PIC2_DATA, ICW4_8086);
    { volatile int i = 0; while(i++ < 100); }

    // Final masks: Keep EVERYTHING masked initially.
    // Drivers will unmask themselves after STI.
    port_byte_out(PIC1_DATA, 0xFF); 
    port_byte_out(PIC2_DATA, 0xFF); 
}

void pic_send_eoi(unsigned char irq) {
    if (irq >= 8)
        port_byte_out(PIC2_COMMAND, 0x20);
    port_byte_out(PIC1_COMMAND, 0x20);
}

void irq_set_mask(unsigned char irq_line) {
    uint16_t port;
    uint8_t oldv, newv;
 
    if(irq_line < 8) {
        port = PIC1_DATA;
    } else {
        port = PIC2_DATA;
        irq_line -= 8;
    }
    oldv = port_byte_in(port);
    newv = oldv | (1 << irq_line);
    serial_write_string("PIC: set_mask port=");
    serial_write_hex((uint32_t)port);
    serial_write_string(" old=");
    serial_write_hex((uint32_t)oldv);
    serial_write_string(" new=");
    serial_write_hex((uint32_t)newv);
    serial_write_string("\r\n");
    port_byte_out(port, newv);        
}
 
void irq_clear_mask(unsigned char irq_line) {
    uint16_t port;
    uint8_t oldv, newv;
 
    if(irq_line < 8) {
        port = PIC1_DATA;
    } else {
        port = PIC2_DATA;
        irq_line -= 8;
    }
    oldv = port_byte_in(port);
    newv = oldv & ~(1 << irq_line);
    serial_write_string("PIC: clear_mask port=");
    serial_write_hex((uint32_t)port);
    serial_write_string(" old=");
    serial_write_hex((uint32_t)oldv);
    serial_write_string(" new=");
    serial_write_hex((uint32_t)newv);
    serial_write_string("\r\n");
    port_byte_out(port, newv);        
}
