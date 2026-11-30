#include "mouse.h"
#include "pic.h"
#include "isr.h"
#include "util.h"
#include "user_profile.h"

extern void port_byte_out(uint16_t port, uint8_t data);
extern uint8_t port_byte_in(uint16_t port);

volatile int32_t mouse_x = 400;
volatile int32_t mouse_y = 300;
volatile uint8_t mouse_buttons = 0;
volatile uint8_t mouse_updated = 0;
volatile uint8_t mouse_irq_enabled = 0;
volatile uint8_t mouse_irq_seen = 0;
volatile uint32_t mouse_last_update_tick = 0;
static uint32_t mouse_debug_last_log_tick = 0;

static void mouse_drain_output(void) {
    for (int i = 0; i < 32; i++) {
        if ((port_byte_in(0x64) & 1) == 0) {
            break;
        }
        (void)port_byte_in(0x60);
    }
}

static int mouse_expect_ack(uint8_t expected) {
    uint8_t data = 0;

    for (int i = 0; i < 8; i++) {
        if (mouse_read(&data) != 0) {
            return -1;
        }
        if (data == expected) {
            return 0;
        }
        if (data == 0xFE) {
            return -1;
        }
    }

    return -1;
}

int mouse_wait(uint8_t type) {
    uint32_t timeout = 50000;
    if (type == 0) {
        while (timeout--) {
            if ((port_byte_in(0x64) & 1) == 1) return 0;
        }
    } else {
        while (timeout--) {
            if ((port_byte_in(0x64) & 2) == 0) return 0;
        }
    }
    return -1;
}

int mouse_write(uint8_t data) {
    if (mouse_wait(1) != 0) return -1;
    port_byte_out(0x64, 0xD4);
    if (mouse_wait(1) != 0) return -1;
    port_byte_out(0x60, data);
    return 0;
}

int mouse_read(uint8_t* data) {
    if ((port_byte_in(0x64) & 1) == 0) return -1;
    *data = port_byte_in(0x60);
    return 0;
}

static int32_t mouse_apply_speed(int8_t delta) {
    user_profile_t* profile = user_profile_get_current();
    int speed = profile ? profile->mouse_speed : 5;
    if (speed < 1) speed = 1;
    if (speed > 10) speed = 10;

    int32_t scaled = ((int32_t)delta * (speed + 1)) / 5;
    if (scaled == 0 && delta != 0) {
        scaled = (delta > 0) ? 1 : -1;
    }
    return scaled;
}

void mouse_handler() {
    static uint8_t mouse_cycle = 0;
    static int8_t mouse_packet[3];
    uint8_t data = 0;

    mouse_updated = 0;

    for (int i = 0; i < 32; i++) {
        if (mouse_read(&data) != 0) {
            break;
        }

        switch (mouse_cycle) {
            case 0:
                // PS/2 packet sync: only the first byte is guaranteed to have bit 3 set.
                // Do not treat subsequent bytes (dx/dy) as headers based on bit 3.
                if (!(data & 0x08)) {
                    break;
                }
                mouse_packet[0] = (int8_t)data;
                mouse_cycle = 1;
                break;
            case 1:
                mouse_packet[1] = (int8_t)data;
                mouse_cycle = 2;
                break;
            case 2:
                mouse_packet[2] = (int8_t)data;

                // Process mouse packet
                mouse_buttons = mouse_packet[0] & 0x07;

                int8_t dx = mouse_packet[1];
                int8_t dy = mouse_packet[2];

                mouse_x += mouse_apply_speed(dx);
                mouse_y -= mouse_apply_speed(dy); // Invert Y axis

                // Clamp mouse coordinates to the actual video mode
                extern uint32_t get_screen_width(void);
                extern uint32_t get_screen_height(void);
                int32_t max_x = (int32_t)get_screen_width() - 1;
                int32_t max_y = (int32_t)get_screen_height() - 1;
                if (max_x < 0) max_x = 0;
                if (max_y < 0) max_y = 0;
                if (mouse_x < 0) mouse_x = 0;
                if (mouse_y < 0) mouse_y = 0;
                if (mouse_x > max_x) mouse_x = max_x;
                if (mouse_y > max_y) mouse_y = max_y;

                mouse_updated = 1;
                extern volatile uint32_t timer_ticks;
                mouse_last_update_tick = timer_ticks;
                mouse_cycle = 0;
                break;
        }
    }
}

int init_mouse() {
    uint8_t status = 0;

    mouse_drain_output();
    serial_write_string("mouse:init drain done\r\n");

    if (mouse_wait(1) != 0) {
        serial_write_string("mouse:init wait(1) before A8 failed\r\n");
        goto fail;
    }
    port_byte_out(0x64, 0xA8);
    serial_write_string("mouse:init wrote A8\r\n");

    if (mouse_wait(1) != 0) {
        serial_write_string("mouse:init wait(1) before 0x20 failed\r\n");
        goto fail;
    }
    port_byte_out(0x64, 0x20);
    serial_write_string("mouse:init wrote 0x20 to 0x64\r\n");

    // Wait for the controller to place the config byte on 0x60. Some
    // environments may be slow; retry a few times with a small delay.
    int retry = 0;
    while (retry < 5) {
        if (mouse_wait(0) == 0) {
            status = port_byte_in(0x60);
            break;
        }
        delay(1000);
        retry++;
    }
    if (retry >= 5) {
        serial_write_string("mouse:init wait(0) for status read failed after retries - trying fallback\r\n");

        // Fallback: try to initialize the mouse device directly even if we
        // couldn't read the controller command byte. Some QEMU or VM
        // configurations may not respond to the 0x20 command but still
        // accept device commands.
        if (mouse_write(0xF6) != 0) {
            serial_write_string("mouse:fallback write 0xF6 failed\r\n");
            goto fail;
        }
        if (mouse_expect_ack(0xFA) != 0) {
            serial_write_string("mouse:fallback expect ack for 0xF6 failed\r\n");
            goto fail;
        }
        if (mouse_write(0xF4) != 0) {
            serial_write_string("mouse:fallback write 0xF4 failed\r\n");
            goto fail;
        }
        if (mouse_expect_ack(0xFA) != 0) {
            serial_write_string("mouse:fallback expect ack for 0xF4 failed\r\n");
            goto fail;
        }

        // Best-effort controller configuration: even if 0x20 read fails, try to
        // enable IRQ12 forwarding by writing a conservative command byte.
        // Enable keyboard IRQ1 (bit0) and mouse IRQ12 (bit1); ensure mouse clock
        // isn't disabled (clear bit5).
        status = 0x03;
        if (mouse_wait(1) == 0) {
            port_byte_out(0x64, 0x60);
            if (mouse_wait(1) == 0) {
                port_byte_out(0x60, (uint8_t)(status & (uint8_t)~0x20));
            }
        }
        mouse_drain_output();

        serial_write_string("mouse:init fallback success\r\n");
        return 0;
    }
    serial_write_string("mouse:init read controller status\r\n");
    status |= 0x02;
    status &= (uint8_t)~0x20;

    if (mouse_wait(1) != 0) {
        serial_write_string("mouse:init wait(1) before 0x60 failed\r\n");
        goto fail;
    }
    port_byte_out(0x64, 0x60);
    serial_write_string("mouse:init wrote 0x60\r\n");
    if (mouse_wait(1) != 0) {
        serial_write_string("mouse:init wait(1) before write status failed\r\n");
        goto fail;
    }
    port_byte_out(0x60, status);
    serial_write_string("mouse:init wrote status to 0x60\r\n");
    mouse_drain_output();

    if (mouse_wait(1) == 0) {
        port_byte_out(0x64, 0x20);
        if (mouse_wait(0) == 0) {
            (void)port_byte_in(0x60);
        }
    }

    if (mouse_write(0xF6) != 0) {
        serial_write_string("mouse:init write 0xF6 failed\r\n");
        goto fail;
    }
    if (mouse_expect_ack(0xFA) != 0) {
        serial_write_string("mouse:init expect ack for 0xF6 failed\r\n");
        goto fail;
    }

    if (mouse_write(0xF4) != 0) {
        serial_write_string("mouse:init write 0xF4 failed\r\n");
        goto fail;
    }
    if (mouse_expect_ack(0xFA) != 0) {
        serial_write_string("mouse:init expect ack for 0xF4 failed\r\n");
        goto fail;
    }

    serial_write_string("mouse:init success\r\n");
    return 0;

fail:
    return -1;
}

void enable_mouse_irq() {
    // Keep IRQ12 masked until interrupt delivery is reliable. The main loop
    // already polls the PS/2 controller and feeds packets to mouse_handler().
    mouse_irq_enabled = 0;
}
