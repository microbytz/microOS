#include "keyboard.h"
#include "isr.h"
#include "pic.h"
#include "util.h"
#include "process.h"
#include "signal.h"

// Basic mapping for Set 1 scancodes (US QWERTY)
static char kbd_us[128] = {
    0, 0, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', 0, 0,
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', 0, 0,
    'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\',
    'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0, '*', 0, ' '
};

// Shifted mapping for non-letter keys (US QWERTY)
static char kbd_us_shift[128] = {
    0, 0, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', 0, 0,
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', 0, 0,
    'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0, '|',
    'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0, '*', 0, ' '
};

// Circular buffer
#define KBD_BUFFER_SIZE 128
char kbd_buffer[KBD_BUFFER_SIZE];
volatile int kbd_head = 0;
volatile int kbd_tail = 0;
static volatile uint8_t keyboard_translation_enabled = 1;


extern uint8_t port_byte_in(uint16_t port);
extern void port_byte_out(uint16_t port, uint8_t data);
extern void serial_write_char(char c);
extern void serial_write_string(const char* s);
extern void serial_write_hex(uint32_t n);

// Helper to push a character into the keyboard circular buffer
void kbd_push_char(char ch) {
    int next_head = (kbd_head + 1) % KBD_BUFFER_SIZE;
    if (next_head != kbd_tail) {
        kbd_buffer[kbd_head] = ch;
        kbd_head = next_head;
    }
}

static int keyboard_wait_controller(uint8_t type) {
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

static int keyboard_read_controller_status(uint8_t* status_out) {
    uint8_t status = 0;
    if (keyboard_wait_controller(1) != 0) {
        return -1;
    }
    port_byte_out(0x64, 0x20);
    if (keyboard_wait_controller(0) != 0) {
        return -1;
    }
    status = port_byte_in(0x60);
    if (status_out) {
        *status_out = status;
    }
    return 0;
}

static int keyboard_write_controller_status(uint8_t status) {
    if (keyboard_wait_controller(1) != 0) {
        return -1;
    }
    port_byte_out(0x64, 0x60);
    if (keyboard_wait_controller(1) != 0) {
        return -1;
    }
    port_byte_out(0x60, status);
    return 0;
}

// Convert Set 2 scancode to Set 1 so the existing key maps stay valid.
static uint8_t set2_to_set1(uint8_t scancode) {
    switch (scancode) {
        case 0x76: return 0x01; // Esc
        case 0x16: return 0x02; // 1
        case 0x1E: return 0x03; // 2
        case 0x26: return 0x04; // 3
        case 0x25: return 0x05; // 4
        case 0x2E: return 0x06; // 5
        case 0x36: return 0x07; // 6
        case 0x3D: return 0x08; // 7
        case 0x3E: return 0x09; // 8
        case 0x46: return 0x0A; // 9
        case 0x45: return 0x0B; // 0
        case 0x4E: return 0x0C; // -
        case 0x55: return 0x0D; // =
        case 0x66: return 0x0E; // Backspace
        case 0x0D: return 0x0F; // Tab
        case 0x15: return 0x10; // Q
        case 0x1D: return 0x11; // W
        case 0x24: return 0x12; // E
        case 0x2D: return 0x13; // R
        case 0x2C: return 0x14; // T
        case 0x35: return 0x15; // Y
        case 0x3C: return 0x16; // U
        case 0x43: return 0x17; // I
        case 0x44: return 0x18; // O
        case 0x4D: return 0x19; // P
        case 0x54: return 0x1A; // [
        case 0x5B: return 0x1B; // ]
        case 0x5A: return 0x1C; // Enter
        case 0x14: return 0x1D; // LCtrl
        case 0x1C: return 0x1E; // A
        case 0x1B: return 0x1F; // S
        case 0x23: return 0x20; // D
        case 0x2B: return 0x21; // F
        case 0x34: return 0x22; // G
        case 0x33: return 0x23; // H
        case 0x3B: return 0x24; // J
        case 0x42: return 0x25; // K
        case 0x4B: return 0x26; // L
        case 0x4C: return 0x27; // ;
        case 0x52: return 0x28; // '
        case 0x0E: return 0x29; // `
        case 0x12: return 0x2A; // LShift
        case 0x5D: return 0x2B; // backslash key
        case 0x1A: return 0x2C; // Z
        case 0x22: return 0x2D; // X
        case 0x21: return 0x2E; // C
        case 0x2A: return 0x2F; // V
        case 0x32: return 0x30; // B
        case 0x31: return 0x31; // N
        case 0x3A: return 0x32; // M
        case 0x41: return 0x33; // ,
        case 0x49: return 0x34; // .
        case 0x4A: return 0x35; // /
        case 0x59: return 0x36; // RShift
        case 0x7C: return 0x37; // *
        case 0x11: return 0x38; // LAlt
        case 0x29: return 0x39; // Space
        case 0x58: return 0x3A; // CapsLock
        case 0x05: return 0x3B; // F1
        case 0x06: return 0x3C; // F2
        case 0x04: return 0x3D; // F3
        case 0x0C: return 0x3E; // F4
        case 0x03: return 0x3F; // F5
        case 0x0B: return 0x40; // F6
        case 0x83: return 0x41; // F7
        case 0x0A: return 0x42; // F8
        case 0x01: return 0x43; // F9
        case 0x09: return 0x44; // F10
        case 0x77: return 0x45; // NumLock
        case 0x7E: return 0x46; // ScrollLock
        case 0x6C: return 0x47; // Home
        case 0x75: return 0x48; // Up
        case 0x7D: return 0x49; // PgUp
        case 0x7B: return 0x4A; // -
        case 0x6B: return 0x4B; // Left
        case 0x73: return 0x4C; // Center
        case 0x74: return 0x4D; // Right
        case 0x79: return 0x4E; // +
        case 0x69: return 0x4F; // End
        case 0x72: return 0x50; // Down
        case 0x7A: return 0x51; // PgDn
        case 0x70: return 0x52; // Ins
        case 0x71: return 0x53; // Del
    }
    return 0;
}

static uint8_t set2_extended_to_set1(uint8_t scancode) {
    switch (scancode) {
        case 0x14: return 0x1D; // RCtrl
        case 0x11: return 0x38; // RAlt
        case 0x75: return 0x48; // Up
        case 0x72: return 0x50; // Down
        case 0x6B: return 0x4B; // Left
        case 0x74: return 0x4D; // Right
        case 0x6C: return 0x47; // Home
        case 0x70: return 0x52; // Insert
        case 0x71: return 0x53; // Delete
        case 0x7D: return 0x49; // Page Up
        case 0x7A: return 0x51; // Page Down
        case 0x69: return 0x4F; // End
    }
    return 0;
}


static uint8_t extended = 0;
static uint8_t break_prefix = 0;
static uint8_t shift = 0;
static uint8_t ctrl = 0;
static uint8_t alt = 0;
static uint8_t caps = 0;

// Modifier bits for GUI key events: bit0 shift, bit1 ctrl, bit2 alt, bit3 caps.
uint8_t kbd_modifiers(void) {
    return (uint8_t)(shift | (ctrl << 1) | (alt << 2) | (caps << 3));
}

void keyboard_callback(registers_t* regs) {
    uint8_t scancode = port_byte_in(0x60);

    (void)regs;

    if (scancode == 0xE0) { extended = 1; return; }
    if (scancode == 0xF0) { break_prefix = 1; return; }

    uint8_t released = 0;
    uint8_t code = 0;
    uint8_t raw = scancode;

    released = break_prefix ? 1 : 0;
    if (raw & 0x80) {
        released = 1;
        raw &= 0x7F;
    }
    code = extended ? set2_extended_to_set1(raw) : set2_to_set1(raw);
    if (code == 0) {
        code = raw;
    }
    break_prefix = 0;

    if (extended) {
        code = set2_extended_to_set1(raw);
        if (code == 0) {
            code = raw;
        }
        extended = 0;
    }

    if (released) {
        if (code == 0x2A || code == 0x36) { shift = 0; return; }
        if (code == 0x1D) { ctrl = 0; return; }
        if (code == 0x38) { alt = 0; return; }
        return;
    }

    if (shift && code == 0x44) {
        extern int desktop_explorer_context(void);
        if (desktop_explorer_context()) return;
    }
    if (ctrl && shift && code == 0x31) {
        extern void desktop_toggle_notifications(void);
        desktop_toggle_notifications(); return;
    }
    if (ctrl && code == 0x01) { extern void desktop_toggle_start(void); desktop_toggle_start(); return; }
    if (ctrl && alt && (code==0x4B || code==0x4D || code==0x48)) {
        extern void desktop_snap_focused(int);
        desktop_snap_focused(code==0x4B ? 1 : code==0x4D ? 2 : 3); return;
    }
    if (code == 0x2A || code == 0x36) { shift = 1; return; }
    if (code == 0x1D) { ctrl = 1; return; }
    if (code == 0x38) { alt = 1; return; }
    if (code == 0x3A) { caps = !caps; return; }

    static uint8_t numlock = 0;
    if (code == 0x45) { numlock = !numlock; return; }

    // Numpad - and + type their character regardless of NumLock.
    if (code == 0x4A) { kbd_push_char('-'); return; }
    if (code == 0x4E) { kbd_push_char('+'); return; }

    // Numpad digits when NumLock is on (same scancodes as the arrows).
    if (numlock && code >= 0x47 && code <= 0x53) {
        static const char npad[13] = "789-456+1230.";
        kbd_push_char(npad[code - 0x47]);
        return;
    }

    // F1-F10 → standard ANSI sequences so apps/terminals can bind them.
    if (code >= 0x3B && code <= 0x44) {
        static const char* fkey[10] = {
            "\x1BOP", "\x1BOQ", "\x1BOR", "\x1BOS",
            "\x1B[15~", "\x1B[17~", "\x1B[18~",
            "\x1B[19~", "\x1B[20~", "\x1B[21~"
        };
        for (const char* p = fkey[code - 0x3B]; *p; p++) kbd_push_char(*p);
        return;
    }

    if (code==0x48 || code==0x50) {
        extern int desktop_start_move(int);
        if (desktop_start_move(code==0x48 ? -1 : 1)) return;
    }
    if (code == 0x48) {
        kbd_push_char('\x1B');
        kbd_push_char('[');
        kbd_push_char('A');
        return;
    }
    if (code == 0x50) {
        kbd_push_char('\x1B');
        kbd_push_char('[');
        kbd_push_char('B');
        return;
    }
    if (code == 0x4B) {
        kbd_push_char('\x1B');
        kbd_push_char('[');
        kbd_push_char('D');
        return;
    }
    if (code == 0x4D) {
        kbd_push_char('\x1B');
        kbd_push_char('[');
        kbd_push_char('C');
        return;
    }

    if (alt && code == 0x0F) { // Tab key
        extern void cycle_windows(void);
        cycle_windows();
        return;
    }

    // Map scancode to character and apply modifiers
    char out = 0;
    if (code < 128) {
        char base = kbd_us[code];
        if (base) {
            if (base >= 'a' && base <= 'z') {
                int eff_shift = shift ^ caps;
                if (eff_shift) out = (char)(base - 'a' + 'A'); else out = base;
            } else {
                if (shift && kbd_us_shift[code]) out = kbd_us_shift[code];
                else out = base;
            }
        }
    }
    
    // Enter / Backspace / Esc
    if (!out) {
        if (code == 0x1C) out = '\n';
        else if (code == 0x0E) out = '\b';
        else if (code == 0x0F) out = '\t';
        else if (code == 0x01) out = 0x1B;
    }

    if (out) {
        if (ctrl) {
            // POSIX terminal control chars become signals to the process
            // owning stdin, not bytes in the input stream.
            char low = out;
            if (low >= 'A' && low <= 'Z') low = (char)(low - 'A' + 'a');
            uint32_t owner = process_stdin_owner();
            int sig = 0;
            if (low == 'c') sig = SIGINT;
            else if (low == 'z') sig = SIGTSTP;
            else if (low == '\\') sig = SIGQUIT;
            // Honor the owner's termios ISIG flag — raw-mode apps get the
            // control byte (0x03) in the stream instead of the signal.
            process_t* op = owner ? process_find_by_pid(owner) : 0;
            if (sig && op && (op->tty_lflag & TTY_ISIG)) { sig_send(owner, sig); return; }
        }
        if (ctrl) out = (char)(out & 0x1F);
        kbd_push_char(out);
    }
}

void init_keyboard() {
    uint8_t status = 0;
    keyboard_translation_enabled = 0;
    if (keyboard_read_controller_status(&status) == 0) {
        // Decoder expects raw Set-2 (0xF0 break prefixes + set2_to_set1 map),
        // so hardware translation (command-byte bit 6) must be OFF —
        // otherwise set-1 bytes get double-translated into wrong keys.
        status &= (uint8_t)~0x40;
        (void)keyboard_write_controller_status(status);
        keyboard_translation_enabled = 0;
    }
    // Handler is registered in kernel.c to avoid duplicate registration
    // Unmask IRQ1 so scancodes are drained; otherwise the PS/2 output buffer fills
    // on first keypress and can block mouse data as well.
    irq_clear_mask(1);
}

int keyboard_has_char() {
    return kbd_head != kbd_tail;
}

char keyboard_getchar() {
    if (kbd_head == kbd_tail) return 0;
    
    char c = kbd_buffer[kbd_tail];
    kbd_tail = (kbd_tail + 1) % KBD_BUFFER_SIZE;
    return c;
}
