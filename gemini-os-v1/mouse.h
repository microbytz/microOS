#ifndef MOUSE_H
#define MOUSE_H

#include <stdint.h>

// Mouse buttons
#define MOUSE_LEFT    0x01
#define MOUSE_RIGHT   0x02
#define MOUSE_MIDDLE  0x04

// Mouse packet structure
typedef struct {
    int32_t x, y;
    int8_t dx, dy;
    uint8_t buttons;
    uint8_t overflow;
} mouse_packet_t;

// Mouse functions
int init_mouse();
int mouse_wait(uint8_t type);
int mouse_write(uint8_t data);
int mouse_read(uint8_t* data);
void mouse_handler();
void enable_mouse_irq();

// Mouse state (shared with IRQ handlers; use volatile)
extern volatile int32_t mouse_x;
extern volatile int32_t mouse_y;
extern volatile uint8_t mouse_buttons;
extern volatile uint8_t mouse_updated;
// Whether mouse IRQ has been enabled (set by enable_mouse_irq)
extern volatile uint8_t mouse_irq_enabled;
// Whether we've observed IRQ-driven mouse events (set by IRQ handler)
extern volatile uint8_t mouse_irq_seen;
// Last timer tick when a mouse packet caused an update
extern volatile uint32_t mouse_last_update_tick;

#endif
