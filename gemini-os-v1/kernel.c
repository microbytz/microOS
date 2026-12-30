#include <stdint.h>
#include "util.h"
#include "idt.h"
#include "pmm.h"
#include "isr.h"
#include "paging.h"
#include "keyboard.h"
#include "gui.h"
#include "desktop_polish.h"
#include "app_store.h"
#include "frame_pacer.h"
#include "desktop.h"
#include "mouse.h"
#include "pic.h"
#include "vesa.h"
#include "process.h"
#include "tss.h"
#include "syscall.h"
#ifdef NETWORK_ENABLED
#include "network.h"
#include "browser.h"
#include "tls.h"
#include "http.h"
#include "appget.h"
#endif
#include "gdt.h"

// Graphics mode
#define GRAPHICS_MODE VESA_1024x768  // Use VESA graphics mode for GUI

// Global system state
uint8_t graphics_initialized = 0;
volatile uint8_t gui_redraw_requested = 0;
volatile uint32_t timer_ticks = 0;
// High-resolution presentation clock. Existing timer_ticks retains its BIOS rate.
volatile uint32_t frame_clock_ticks = 0;
static uint32_t legacy_pit_phase = 0;
static frame_pacer_t desktop_pacer = {0};
#if GEMINI_COMPOSITOR_STATS
static inline uint64_t compstat_read_cycles(void) {
    uint32_t low, high;
    __asm__ volatile("rdtsc" : "=a"(low), "=d"(high) : : "memory");
    return ((uint64_t)high << 32) | low;
}

static void compstat_write_hex64(uint64_t value) {
    static const char digits[] = "0123456789ABCDEF";
    for (int shift = 60; shift >= 0; shift -= 4)
        serial_write_char(digits[(value >> shift) & 15]);
}

static void compstat_write_hex32(uint32_t value) {
    static const char digits[] = "0123456789ABCDEF";
    for (int shift = 28; shift >= 0; shift -= 4)
        serial_write_char(digits[(value >> shift) & 15]);
}
#endif
// Mouse display state: last shown coordinates and a pending flag
volatile int32_t mouse_last_shown_x = 400;
volatile int32_t mouse_last_shown_y = 300;
volatile uint8_t mouse_move_pending = 0;
// Periodic heartbeat to detect mouse freeze without flooding serial
volatile uint32_t mouse_heartbeat_last_tick = 0;
// Track when a mouse move was first observed and left pending
volatile uint32_t mouse_pending_since_tick = 0;

// Main loop iteration last tick
volatile uint32_t main_loop_last_tick = 0;

static void service_pending_mouse_cursor(void) {
    if (!graphics_initialized || !mouse_move_pending) {
        return;
    }
    if (gui_redraw_active()) {
        return;
    }

    __asm__ volatile("cli");
    if (mouse_last_shown_x != mouse_x || mouse_last_shown_y != mouse_y) {
        int32_t old_x = mouse_last_shown_x;
        int32_t old_y = mouse_last_shown_y;
        int32_t new_x = mouse_x;
        int32_t new_y = mouse_y;
        mouse_move_pending = 0;
        mouse_last_shown_x = new_x;
        mouse_last_shown_y = new_y;
        mouse_pending_since_tick = 0;
        move_mouse_cursor((uint32_t)old_x, (uint32_t)old_y,
                          (uint32_t)new_x, (uint32_t)new_y);
    } else {
        mouse_move_pending = 0;
        mouse_pending_since_tick = 0;
    }
    __asm__ volatile("sti");
}

// External function declarations
extern void keyboard_callback(registers_t* regs);

void timer_handler(registers_t* regs) {
    frame_clock_ticks++;
    if (frame_clock_legacy_tick(&legacy_pit_phase)) {
        timer_ticks++;
        scheduler_tick();
    }
    (void)regs;
}

void port_byte_out(uint16_t port, uint8_t data) {
    __asm__ volatile("outb %0, %1" : : "a"(data), "Nd"(port));
}

uint8_t port_byte_in(uint16_t port) {
    uint8_t result;
    __asm__ volatile("inb %1, %0" : "=a"(result) : "Nd"(port));
    return result;
}

// Simple delay function
void delay(uint32_t count) {
    for (volatile uint32_t i = 0; i < count; i++);
}

// Keyboard handler for GUI mode
void gui_keyboard_handler(registers_t* regs) {
    uint8_t scancode = port_byte_in(0x60);
    
    // Handle special keys
    if (scancode == 0x01) { // ESC key
        // Return to text mode?
    }
    // Add more GUI keyboard handling here
}

// Mouse handler wrapper
void gui_mouse_handler(registers_t* regs) {
    static int32_t last_mouse_x = 400;
    static int32_t last_mouse_y = 300;
    static uint8_t last_buttons = 0;
    static volatile uint8_t mouse_handler_active = 0;

    (void)regs;

    // Prevent re-entry into mouse handler to avoid freeze
    if (mouse_handler_active) {
        return;
    }
    mouse_handler_active = 1;

    // Mark that IRQs are being delivered so poll-based fallback can be
    // disabled once we've observed real IRQs from the device.
    mouse_irq_seen = 1;
    static uint8_t mouse_irq_debug_printed = 0;
    if (!mouse_irq_debug_printed) {
        serial_write_string("irq: gui_mouse_handler invoked\r\n");
        mouse_irq_debug_printed = 1;
    }

    mouse_handler();

    if (!graphics_initialized || !mouse_updated) {
        mouse_handler_active = 0;
        return;
    }

    uint8_t needs_redraw = 0;

    // Only treat the press edge as a click to avoid rebuilding the UI continuously.
    if ((mouse_buttons & MOUSE_RIGHT) && !(last_buttons & MOUSE_RIGHT)) {
        needs_redraw = handle_mouse_click(mouse_x, mouse_y, MOUSE_RIGHT);
    } else if ((mouse_buttons & MOUSE_LEFT) && !(last_buttons & MOUSE_LEFT)) {
        needs_redraw = handle_mouse_click(mouse_x, mouse_y, MOUSE_LEFT);
    } else if ((mouse_buttons & MOUSE_LEFT) && (last_buttons & MOUSE_LEFT)) {
        needs_redraw = handle_mouse_drag(mouse_x, mouse_y);
    } else if (!(mouse_buttons & MOUSE_LEFT) && (last_buttons & MOUSE_LEFT)) {
        needs_redraw = handle_mouse_release(mouse_x, mouse_y, MOUSE_LEFT);
    }

    if (needs_redraw) {
        gui_redraw_requested = 1;
    } else if (mouse_x != last_mouse_x || mouse_y != last_mouse_y) {
        mouse_move_pending = 1;
        mouse_pending_since_tick = timer_ticks;
    }

    last_mouse_x = mouse_x;
    last_mouse_y = mouse_y;
    last_buttons = mouse_buttons;

    mouse_handler_active = 0;
}

// Poll mouse for data (called from main loop)
void poll_mouse() {
    static int32_t last_mouse_x = 400;
    static int32_t last_mouse_y = 300;
    static uint8_t last_buttons = 0;

    // Prefer IRQ-driven handling, but fall back to polling if IRQs go quiet.
    // This keeps the cursor responsive even if the interrupt source stalls.
    if (mouse_irq_enabled && mouse_irq_seen) {
        extern volatile uint32_t mouse_last_update_tick;
        if ((uint32_t)(timer_ticks - mouse_last_update_tick) < 20) {
            return;
        }
    }

    // Check if mouse data is available.
    extern uint8_t port_byte_in(uint16_t port);
    uint8_t status = port_byte_in(0x64);
    if ((status & 1) == 0) {
        return;  // No data available
    }

    // If output buffer is full but bit5 is clear, data came from keyboard —
    // leave it for the keyboard path instead of consuming it as a mouse byte.
    if (!(status & 0x20)) {
        return;
    }

    mouse_handler();

    if (!graphics_initialized || !mouse_updated) {
        return;
    }

    uint8_t needs_redraw = 0;

    // Only treat the press edge as a click to avoid rebuilding the UI continuously.
    if ((mouse_buttons & MOUSE_RIGHT) && !(last_buttons & MOUSE_RIGHT)) {
        needs_redraw = handle_mouse_click(mouse_x, mouse_y, MOUSE_RIGHT);
    } else if ((mouse_buttons & MOUSE_LEFT) && !(last_buttons & MOUSE_LEFT)) {
        needs_redraw = handle_mouse_click(mouse_x, mouse_y, MOUSE_LEFT);
    } else if ((mouse_buttons & MOUSE_LEFT) && (last_buttons & MOUSE_LEFT)) {
        needs_redraw = handle_mouse_drag(mouse_x, mouse_y);
    } else if (!(mouse_buttons & MOUSE_LEFT) && (last_buttons & MOUSE_LEFT)) {
        needs_redraw = handle_mouse_release(mouse_x, mouse_y, MOUSE_LEFT);
    }

    if (needs_redraw) {
        gui_redraw_requested = 1;
    } else if (mouse_x != last_mouse_x || mouse_y != last_mouse_y) {
        mouse_move_pending = 1;
        mouse_pending_since_tick = timer_ticks;
    }

    last_mouse_x = mouse_x;
    last_mouse_y = mouse_y;
    last_buttons = mouse_buttons;
}

// Poll keyboard for data (called from main loop)
void poll_keyboard() {
    extern int keyboard_has_char();
    extern char keyboard_getchar();
    extern window_t* get_focused_window();
    extern void terminal_input_char(window_t* win, char c);
    extern void editor_input_char(window_t* win, char c);
    extern void explorer_input_char(window_t* win, char c);
    extern void file_dialog_input_char(window_t* win, char c);
    extern void calculator_input_char(window_t* win, char c);
    extern void notepad_input_char(window_t* win, char c);
    extern void snake_input_char(window_t* win, char c);
    extern void pong_input_char(window_t* win, char c);
    extern void geometry_dash_input_char(window_t* win, char c);
    extern void snake_update_game(window_t* win);
    extern void pong_update_game(window_t* win);
    extern void geometry_dash_update_game(window_t* win);

    if (!graphics_initialized) {
        return;
    }

    while (keyboard_has_char()) {
        char c = keyboard_getchar();
        if (c == 0) break;
        if (desktop_global_key(c)) continue;
        window_t *store = get_focused_window();
        if (store && store->type == WINDOW_TYPE_APP_STORE) {
            store_key(store, c);
            continue;
        }

        // A POSIX process holding console stdin eats keys before windows.
        extern uint32_t process_stdin_owner(void);
        extern int posix_stdin_push(char c);
        extern void process_set_stdin_owner(uint32_t pid);
        if (process_stdin_owner() != 0) {
            // Echo the typed key into the owner's console window so the
            // user can see line-oriented input (REPLs, shells).
            extern process_t* process_find_by_pid(uint32_t pid);
            extern void console_window_write(window_t* win, const char* buf, uint32_t len);
            process_t* owner = process_find_by_pid(process_stdin_owner());
            // A dead owner can linger one scheduler tick before the reaper
            // clears ownership — hand keys back to windows instead of a corpse.
            if (!owner || owner->state == PROCESS_STATE_TERMINATED) {
                process_set_stdin_owner(0);
            } else {
                posix_stdin_push(c);
                // Honor the owner's termios echo flag: shells/readline set
                // raw or noecho modes and echo input themselves.
                if (owner->console_win && (owner->tty_lflag & TTY_ECHO)) {
                    console_window_write(owner->console_win, &c, 1);
                }
                continue;
            }
        } else {
            // Typeahead preservation: no owner right now, but a shell that
            // released stdin for its foreground child leaves a sticky
            // session — keys typed while the command runs still queue in
            // the ring (posix tty input queue semantics) instead of being
            // scattered into whatever desktop window happens to be focused.
            extern uint32_t process_stdin_session(void);
            extern void process_clear_stdin_session(void);
            extern process_t* process_find_by_pid(uint32_t pid);
            extern void console_window_write(window_t* win, const char* buf, uint32_t len);
            uint32_t sp = process_stdin_session();
            process_t* sess = sp ? process_find_by_pid(sp) : 0;
            if (sess && sess->state != PROCESS_STATE_TERMINATED) {
                posix_stdin_push(c);
                if (sess->console_win && (sess->tty_lflag & TTY_ECHO)) {
                    console_window_write(sess->console_win, &c, 1);
                }
                continue;
            } else if (sp) {
                process_clear_stdin_session();   // dead session — flush junk
            }
        }

        // Route keyboard input to active window
        window_t* focused = get_focused_window();
        if (focused) {
            // App-owned (ring-3) windows get the key as an event instead
            if (focused->owner_pid) {
                extern void gui_push_event(window_t*, uint32_t, uint32_t, uint32_t, uint32_t);
                extern uint8_t kbd_modifiers(void);
                gui_push_event(focused, APP_EVT_KEY, (uint32_t)(uint8_t)c,
                               (uint32_t)kbd_modifiers(), 0);
                continue;
            }
            if (focused->type == WINDOW_TYPE_TERMINAL) {
                terminal_input_char(focused, c);
                gui_request_window_redraw(focused);
            } else if (focused->type == WINDOW_TYPE_CONSOLE) {
                extern void console_input_char(window_t* win, char c);
                console_input_char(focused, c);
                gui_request_window_redraw(focused);
            } else if (focused->type == WINDOW_TYPE_EDITOR) {
                editor_input_char(focused, c);
                gui_request_window_redraw(focused);
            } else if (focused->type == WINDOW_TYPE_EXPLORER) {
                explorer_input_char(focused, c);
                gui_request_window_redraw(focused);
            } else if (focused->type == WINDOW_TYPE_FILE_DIALOG) {
                file_dialog_input_char(focused, c);
                gui_request_window_redraw(focused);
            } else if (focused->type == WINDOW_TYPE_CALCULATOR) {
                calculator_input_char(focused, c);
                gui_request_window_redraw(focused);
            } else if (focused->type == WINDOW_TYPE_NOTEPAD) {
                notepad_input_char(focused, c);
                gui_request_window_redraw(focused);
            } else if (focused->type == WINDOW_TYPE_SNAKE) {
                snake_input_char(focused, c);
                gui_request_window_redraw(focused);
            } else if (focused->type == WINDOW_TYPE_PONG) {
                pong_input_char(focused, c);
                gui_request_window_redraw(focused);
            } else if (focused->type == WINDOW_TYPE_GEOMETRY_DASH) {
                geometry_dash_input_char(focused, c);
                gui_request_window_redraw(focused);
            } else if (focused->type == WINDOW_TYPE_BROWSER) {
                extern void browser_input_char(window_t* win, char c);
                browser_input_char(focused, c);
                gui_request_window_redraw(focused);
            }
        }
    }
}

// Test function to launch a user-mode process
void test_user_mode_loader(void) {
    serial_write_string("Testing user-mode loader...\r\n");

    // Simple user-mode test binary:
    // mov eax, 0 (SYS_GET_TICKS)
    // int 0x80
    // mov eax, 12 (SYS_PROCESS_EXIT)
    // mov ebx, 0
    // int 0x80
    // hlt
    // jmp $
    static uint8_t user_test_binary[] = {
        0xB8, 0x00, 0x00, 0x00, 0x00,  // mov eax, 0
        0xCD, 0x80,                    // int 0x80
        0xB8, 0x0C, 0x00, 0x00, 0x00,  // mov eax, 12 (SYS_PROCESS_EXIT)
        0xBB, 0x00, 0x00, 0x00, 0x00,  // mov ebx, 0
        0xCD, 0x80,                    // int 0x80
        0xF4,                          // hlt
        0xEB, 0xFE                     // jmp $
    };

    uint32_t binary_size = sizeof(user_test_binary);
    serial_write_string("Binary size: ");
    serial_write_hex(binary_size);
    serial_write_string("\r\n");

    uint32_t pid = process_create_user("USER_TEST", user_test_binary, binary_size, 1);
    if (pid == 0) {
        serial_write_string("Failed to create user process\r\n");
    } else {
        serial_write_string("User process created with PID: ");
        serial_write_hex(pid);
        serial_write_string("\r\n");
    }
}

// Taskwarrior command-sequence driver: user procs only run when the main
// loop yields, so each stage is launched from the loop after the previous
// process exits.
static fs_node_t* task_seq_elf = 0;
static int task_seq_stage = 0;
static uint32_t task_seq_pid = 0;
static const char* task_seq_cmds[] = {
    "add buy milk",
    "list",
    "1 done",
    "list",
    0
};

static void task_seq_tick(void) {
    if (!task_seq_elf || !task_seq_cmds[task_seq_stage]) return;
    extern int gemini_exe_load_args(fs_node_t*, const char*);
    extern int process_is_alive(uint32_t);
    if (!task_seq_pid) {
        int r = gemini_exe_load_args(task_seq_elf, task_seq_cmds[task_seq_stage]);
        serial_write_string(r > 0 ? "APPTEST: task '" : "APPTEST: task FAILED '");
        serial_write_string(task_seq_cmds[task_seq_stage]);
        serial_write_string("'\r\n");
        if (r > 0) task_seq_pid = (uint32_t)r; else task_seq_stage++;
    } else if (!process_is_alive(task_seq_pid)) {
        task_seq_pid = 0;
        task_seq_stage++;
    }
}

#ifdef NETWORK_ENABLED
// Demo of the appget path: download a real ELF binary over HTTP into /APPS,
// persist it with fs_sync, then launch the installed copy. QEMU user-net puts
// the host's loopback at 10.0.2.2 — `python -m http.server 8000` in posix/
// serves TASK.ELF there.
#define NETINSTALL_URL  "http://10.0.2.2:8000/TASK.ELF"
#define NETINSTALL_NAME "TASKNET.ELF"

static int      netinstall_stage = 0;   // 0=settle,1=fetching,2=run-installed,3=done
static uint32_t netinstall_pid = 0;
static int      netinstall_seq = 0;
static const char* netinstall_cmds[] = {
    "add installed-via-network task",
    "list",
    0
};

static void netinstall_tick(void) {
    switch (netinstall_stage) {
    case 0:
        // Wait for the boot task sequence to finish (both binaries share
        // /APPDATA/.task — don't interleave writes) and the NIC to settle.
        if (timer_ticks < 300) return;
        if (task_seq_elf && (task_seq_cmds[task_seq_stage] || task_seq_pid))
            return;
        {
            int r = app_install_from_url(NETINSTALL_URL, NETINSTALL_NAME, 0);
            serial_write_string("NETINSTALL: start r=");
            serial_write_hex((uint32_t)r);
            serial_write_string("\r\n");
            netinstall_stage = (r == 0) ? 1 : 3;
        }
        break;
    case 1:
        if (app_install_busy()) return;
        serial_write_string("NETINSTALL: install finished\r\n");
        netinstall_stage = 2;
        break;
    case 2:
        if (!netinstall_cmds[netinstall_seq]) { netinstall_stage = 3; break; }
        if (!netinstall_pid) {
            fs_node_t* root = fs_get_root();
            fs_node_t* apps = root ? fs_find_child(root, "APPS") : 0;
            fs_node_t* tk = apps ? fs_find_child(apps, NETINSTALL_NAME) : 0;
            extern int gemini_exe_is_valid(fs_node_t*);
            extern int gemini_exe_load_args(fs_node_t*, const char*);
            extern int process_is_alive(uint32_t);
            if (tk && gemini_exe_is_valid(tk)) {
                int r = gemini_exe_load_args(tk, netinstall_cmds[netinstall_seq]);
                serial_write_string("NETINSTALL: run '");
                serial_write_string(netinstall_cmds[netinstall_seq]);
                serial_write_string(r > 0 ? "' ok\r\n" : "' failed\r\n");
                if (r > 0) netinstall_pid = (uint32_t)r; else netinstall_seq++;
            } else {
                serial_write_string("NETINSTALL: installed file missing\r\n");
                netinstall_stage = 3;
            }
        } else {
            extern int process_is_alive(uint32_t);
            if (!process_is_alive(netinstall_pid)) {
                netinstall_pid = 0;
                netinstall_seq++;
            }
        }
        break;
    }
}

// Package-index demo: install "PKGDEMO" by name (INDEX -> PKGDEMO.GPK tar ->
// /APPS), verify the executable + data member landed, then run the binary.
#define PKGINSTALL_NAME "PKGDEMO"

static int      pkginstall_stage = 0;   // 0=wait netinstall,1=fetch,2=verify,3=run,4=pkg-elf,5=done
static int      pkgelf_seq = 0;
static uint32_t pkgelf_pid = 0;
// Exercises the SYS_APPGET path through PKG.ELF itself — repo query, then a
// full install-by-name round trip driven by the user-mode binary.
static const char* pkgelf_cmds[] = { "repo", "install pkgdemo",
                                     "install tools", "install coreutils", 0 };

static void pkginstall_tick(void) {
    switch (pkginstall_stage) {
    case 0:
        if (netinstall_stage != 3) return;    // one http_fetch at a time
        {
            int r = app_install_pkg(PKGINSTALL_NAME, 0);
            serial_write_string("PKGINSTALL: start r=");
            serial_write_hex((uint32_t)r);
            serial_write_string("\r\n");
            pkginstall_stage = (r == 0) ? 1 : 4;
        }
        break;
    case 1:
        if (app_install_busy()) return;
        serial_write_string("PKGINSTALL: install finished\r\n");
        pkginstall_stage = 2;
        break;
    case 2: {
        fs_node_t* root = fs_get_root();
        fs_node_t* apps = root ? fs_find_child(root, "APPS") : 0;
        fs_node_t* elf = apps ? fs_find_child(apps, "PKGDEMO.ELF") : 0;
        fs_node_t* dat = apps ? fs_find_child(apps, "PKGDATA.TXT") : 0;
        extern int gemini_exe_is_valid(fs_node_t*);
        int ok = elf && gemini_exe_is_valid(elf) && dat && dat->size >= 11 &&
                 util_strncmp((const char*)dat->data, "pkg-data-ok", 11) == 0;
        serial_write_string(ok ? "PKGINSTALL: files ok\r\n"
                               : "PKGINSTALL: files MISSING/bad\r\n");
        pkginstall_stage = ok ? 3 : 4;
        break; }
    case 3: {
        fs_node_t* root = fs_get_root();
        fs_node_t* apps = root ? fs_find_child(root, "APPS") : 0;
        fs_node_t* elf = apps ? fs_find_child(apps, "PKGDEMO.ELF") : 0;
        extern int gemini_exe_load_args(fs_node_t*, const char*);
        int r = elf ? gemini_exe_load_args(elf, 0) : -1;
        serial_write_string(r > 0 ? "PKGINSTALL: run ok\r\n"
                                  : "PKGINSTALL: run failed\r\n");
        pkginstall_stage = 4;
        break; }
    case 4: {
        extern int process_is_alive(uint32_t);
        if (pkgelf_pid) {
            if (process_is_alive(pkgelf_pid)) break;
            pkgelf_pid = 0;
            pkgelf_seq++;
        }
        if (!pkgelf_cmds[pkgelf_seq]) {
            serial_write_string("PKGELF: done\r\n");
            pkginstall_stage = 5;
            break;
        }
        // fallthrough to spawn the next command
        fs_node_t* root = fs_get_root();
        fs_node_t* apps = root ? fs_find_child(root, "APPS") : 0;
        fs_node_t* pk = apps ? fs_find_child(apps, "PKG.ELF") : 0;
        extern int gemini_exe_load_args(fs_node_t*, const char*);
        if (!pk) {
            serial_write_string("PKGELF: PKG.ELF missing\r\n");
            pkginstall_stage = 5;
            break;
        }
        int r = gemini_exe_load_args(pk, pkgelf_cmds[pkgelf_seq]);
        serial_write_string("PKGELF: run '");
        serial_write_string(pkgelf_cmds[pkgelf_seq]);
        serial_write_string(r > 0 ? "'\r\n" : "' failed\r\n");
        if (r > 0) pkgelf_pid = (uint32_t)r; else pkgelf_seq++;
        break; }
    case 5: {
        // The TOOLS package just installed HEXDUMP.ELF — prove a repo-shipped
        // binary runs by dumping the data member of PKGDEMO.
        fs_node_t* root = fs_get_root();
        fs_node_t* apps = root ? fs_find_child(root, "APPS") : 0;
        fs_node_t* hx = apps ? fs_find_child(apps, "HEXDUMP.ELF") : 0;
        extern int gemini_exe_load_args(fs_node_t*, const char*);
        int r = hx ? gemini_exe_load_args(hx, "/APPS/PKGDATA.TXT") : -1;
        serial_write_string(r > 0 ? "PKGTOOLS: hexdump spawned\r\n"
                                  : "PKGTOOLS: hexdump missing\r\n");
        pkginstall_stage = 6;
        break; }
    case 6: {
        // COREUTILS just installed GREP.ELF — prove a repo-shipped text tool
        // runs by matching the marker line in PKGDATA.TXT.
        fs_node_t* root = fs_get_root();
        fs_node_t* apps = root ? fs_find_child(root, "APPS") : 0;
        fs_node_t* gp = apps ? fs_find_child(apps, "GREP.ELF") : 0;
        extern int gemini_exe_load_args(fs_node_t*, const char*);
        int r = gp ? gemini_exe_load_args(gp, "-n ok /APPS/PKGDATA.TXT") : -1;
        serial_write_string(r > 0 ? "PKGCORE: grep spawned\r\n"
                                  : "PKGCORE: grep missing\r\n");
        pkginstall_stage = 7;
        break; }
    }
}
#endif

// registry persistence reader: REGTEST1 (main autotest burst) writes
// HKCU\software\gtest\magic and exits, flushing the hive to
// /APPDATA/WINREG.BIN. REGTEST2 launches here — well after REGTEST1's
// winebox process is gone — and PASS proves the cross-process round-trip.
static int      gaptest_stage = 0;
uint32_t        gaptest_reg1_pid = 0;   // set by the autotest burst

static void gaptest_tick(void) {
    extern int gemini_exe_load_args(fs_node_t*, const char*);
    extern int gemini_exe_is_valid(fs_node_t*);
    extern int process_is_alive(uint32_t);
    static int sol_stage = 0;
    fs_node_t* root = fs_get_root();
    fs_node_t* apps = root ? fs_find_child(root, "APPS") : 0;
    fs_node_t* wb = apps ? fs_find_child(apps, "WINEBOX.ELF") : 0;
    // Solitaire launches EARLY and independently of the test burst: the
    // busybox-w32 SYSTEST path intermittently wedges the whole kernel
    // (clock/input/serial all freeze — seen end-to-end at tick ~7000),
    // so a late launch loses every solitaire iteration with it. At tick
    // 150 the burst has barely started; solitaire's WinMain traces land
    // in the serial log long before any freeze can.
    if (!sol_stage && timer_ticks >= 150) {
        sol_stage = 1;
        if (wb && gemini_exe_is_valid(wb)) {
            extern void serial_write_string(const char*);
            extern void serial_write_hex(uint32_t);
            int rc = gemini_exe_load_args(wb, "/APPS/SOL.EXE");
            serial_write_string(rc >= 0 ? "SOLTEST: launched tick=" : "SOLTEST: spawn FAILED tick=");
            serial_write_hex(timer_ticks);
            serial_write_string("\n");
        }
    }
    if (gaptest_stage >= 2) return;
    if (gaptest_stage == 1) {
        gaptest_stage = 2;
        return;
    }
    // Launch REGTEST2 only after REGTEST1's winebox process has exited —
    // the hive flush happens at process exit, so a fixed tick count is a
    // race under TCG. Fallback tick for the no-winebox path.
    int reg1_gone = gaptest_reg1_pid && !process_is_alive(gaptest_reg1_pid);
    if (!reg1_gone && timer_ticks < 1200) return;
    if (wb && gemini_exe_is_valid(wb)) {
        gemini_exe_load_args(wb, "/APPS/REGTEST2.EXE");
        // comdlg32 picker harness — the modal window waits for QMP-driven
        // input; prints DLGTEST: ret=/file= when the dialog closes.
        gemini_exe_load_args(wb, "/APPS/DLGTEST.EXE");
    }
    gaptest_stage = 1;
}

// tcc self-compile demo: drop hello.c into /APPDATA, compile it with TCC.ELF
// (auto-linking /APPS/CRT1.O + LIBC.A + LIBTCC1.A), then run the produced ELF.
// Proves the full on-device toolchain: preprocess -> compile -> link -> exec.
static int      tcctest_stage = 0;   // 0=wait,1=compile,2=run output,3=done
static uint32_t tcctest_pid = 0;

static void tcctest_tick(void) {
    extern int process_is_alive(uint32_t);
    extern int gemini_exe_load_args(fs_node_t*, const char*);
    fs_node_t* root, *apps;
    switch (tcctest_stage) {
    case 0:
        // Run after the app-autotest burst so processes don't pile up.
        if (timer_ticks < 500) return;
        {
            fs_node_t* appdata = fs_get_appdata();
            if (!appdata) { tcctest_stage = 3; break; }
            const char* src =
                "#include <stdio.h>\n"
                "#include <string.h>\n"
                "int main(void) { char b[64]; strcpy(b, \"TCC: on-device compile ok, %d+%d=%d\"); printf(b, 40, 2, 40 + 2); printf(\"\\n\"); return 7; }\n";
            int sl = 0; while (src[sl]) sl++;
            fs_node_t* f = fs_create_file(appdata, "TCHELLO.C", sl);
            if (!f || !f->data) { tcctest_stage = 3; break; }
            memcpy(f->data, src, sl);
            f->size = sl;
            fs_mark_dirty(f);
            tcctest_stage = 1;
        }
        break;
    case 1:
        if (tcctest_pid && process_is_alive(tcctest_pid)) break;
        if (tcctest_pid) { tcctest_stage = 2; tcctest_pid = 0; break; }
        root = fs_get_root();
        apps = root ? fs_find_child(root, "APPS") : 0;
        {
            fs_node_t* tcc = apps ? fs_find_child(apps, "TCC.ELF") : 0;
            int r = tcc ? gemini_exe_load_args(tcc,
                        "-static /APPDATA/tchello.c -o /APPDATA/tcout.elf") : -1;
            serial_write_string(r > 0 ? "TCCTEST: compiling\r\n"
                                      : "TCCTEST: tcc missing\r\n");
            if (r > 0) tcctest_pid = (uint32_t)r; else tcctest_stage = 3;
        }
        break;
    case 2: {
        fs_node_t* appdata = fs_get_appdata();
        fs_node_t* out = appdata ? fs_find_child(appdata, "TCOUT.ELF") : 0;
        extern int gemini_exe_is_valid(fs_node_t*);
        int r = (out && gemini_exe_is_valid(out)) ? gemini_exe_load_args(out, 0) : -1;
        serial_write_string(r > 0 ? "TCCTEST: output spawned\r\n"
                                  : "TCCTEST: output missing/invalid\r\n");
        tcctest_stage = 3;
        break; }
    }
}


__attribute__((section(".text.kernel_main")))
void kernel_main() {
    // Early VGA output to verify kernel is being called
    uint16_t* vga_buffer = (uint16_t*)0xB8000;
    vga_buffer[0] = 0x4F48; // 'H' in white on blue
    vga_buffer[1] = 0x4F45; // 'E' in white on blue
    vga_buffer[2] = 0x4F4C; // 'L' in white on blue
    vga_buffer[3] = 0x4F4C; // 'L' in white on blue
    vga_buffer[4] = 0x4F4F; // 'O' in white on blue
    
    // VGA marker confirms kernel entry — continue with full initialization.
    
    // Early serial markers disabled to prevent hang
    
    // Zero out BSS section
    extern uint32_t _bss_start, _bss_end;
    uint8_t* bss = (uint8_t*)&_bss_start;
    while (bss < (uint8_t*)&_bss_end) {
        *bss++ = 0;
    }

    // Initialize serial immediately with early feedback
    serial_init();
    serial_write_string("==================================\r\n");
    serial_write_string("Kernel starting...\r\n");
    serial_write_string("==================================\r\n");
    
    kernel_log_clear();
    vga_print_string("Kernel starting...\n");
    vga_print_string("Initializing systems...\n");

    // Initialize core systems
    extern uint32_t kernel_end;
    serial_write_string("PMM init...\r\n");
    pmm_init((uint32_t)&kernel_end);
    fpu_init();   // enable x87/SSE before any ring-3 process runs
    serial_write_string("PMM ok\r\n");

    serial_write_string("Paging init...\r\n");
    // Direct COM1 marker before paging_init
    __asm__ volatile("mov $0x3F8, %%dx; mov $'B', %%al; out %%al, %%dx" ::: "dx", "al");
    paging_init();
    power_init();
    // Direct COM1 marker after paging_init
    __asm__ volatile("mov $0x3F8, %%dx; mov $'A', %%al; out %%al, %%dx" ::: "dx", "al");
    // Extra tight marker and quick serial to verify we returned to C
    __asm__ volatile("mov $0x3F8, %%dx; mov $'M', %%al; out %%al, %%dx" ::: "dx", "al");
    serial_write_string("Paging ok\r\n");

    // Set up IDT and interrupts
    serial_write_string("IDT init...\r\n");
    set_idt();
    serial_write_string("IDT ok\r\n");

    // Install kernel GDT with TSS so ring-3 processes can trap into ring-0
    tss_init();
    
    // Initialize process management
    serial_write_string("Process init...\r\n");
    process_init();
    serial_write_string("Process ok\r\n");

    // Run a small user-mode smoke test so the ring-3 path stays exercised.
    serial_write_string("User mode test...\r\n");
#if defined(GEMINI_BOOT_SELFTESTS) && GEMINI_BOOT_SELFTESTS
    test_user_mode_loader();
#endif
    serial_write_string("User mode ok\r\n");

    // Network init deferred until after desktop (see graphics block below)
    
    // Register GUI interrupt handlers
    serial_write_string("Registering interrupt handlers...\r\n");
    register_interrupt_handler(32, timer_handler);        // Timer
    register_interrupt_handler(33, keyboard_callback);    // Keyboard (use proper handler)
    register_interrupt_handler(44, gui_mouse_handler);    // Mouse
    
    // Enable devices
    serial_write_string("Keyboard init...\r\n");
    init_keyboard();
    serial_write_string("Keyboard ok\r\n");
    
    // Initialize file system
    extern void fs_init(void);
    serial_write_string("FS init...\r\n");
    fs_init();
    store_recover_updates();
    { extern uint32_t pmm_free_count(void); serial_write_string("BOOT: post-fs free=");
      serial_write_hex(pmm_free_count()); serial_write_string("\r\n"); }
    serial_write_string("FS ok\r\n");

#ifndef GEMINI_BOOT_SELFTESTS
#define GEMINI_BOOT_SELFTESTS 0
#endif
#if GEMINI_BOOT_SELFTESTS
    // App-loader smoke test: find /APPS/HELLO.GEXE and launch it as a
    // ring-3 process. It should run (create a window, sleep, then exit).
    {
        extern fs_node_t* fs_get_root(void);
        extern fs_node_t* fs_find_child(fs_node_t*, const char*);
        extern int gemini_exe_is_valid(fs_node_t*);
        extern int gemini_exe_load(fs_node_t*);
        fs_node_t* root = fs_get_root();
        fs_node_t* apps = root ? fs_find_child(root, "APPS") : 0;
        // P6 test chain: FILETEST creates /APPDATA/TEST.TXT, then the
        // vendored upstream CAT.ELF reads it via argv.
        fs_node_t* app = apps ? fs_find_child(apps, "FILETEST.ELF") : 0;
        if (app && gemini_exe_is_valid(app)) {
            serial_write_string("APPTEST: launching app\r\n");
            int r = gemini_exe_load(app);
            serial_write_string(r > 0 ? "APPTEST: launched\r\n" : "APPTEST: load failed\r\n");
        }
        if (apps) {
            extern int gemini_exe_load_args(fs_node_t*, const char*);
            fs_node_t* pp = fs_find_child(apps, "PIPETEST.ELF");
            if (pp && gemini_exe_is_valid(pp))
                gemini_exe_load_args(pp, 0);
            // lsprobe: bisects the ls exit-frame corruption step by step.
            fs_node_t* lp = fs_find_child(apps, "LSPROBE.ELF");
            if (lp && gemini_exe_is_valid(lp))
                gemini_exe_load_args(lp, "/APPS/BASH.ELF");
            fs_node_t* ls = fs_find_child(apps, "LS.ELF");
            if (ls && gemini_exe_is_valid(ls)) {
                int r = gemini_exe_load_args(ls, "-l /APPDATA");
                serial_write_string(r > 0 ? "APPTEST: ls launched\r\n"
                                          : "APPTEST: ls failed\r\n");
            }
            fs_node_t* st = fs_find_child(apps, "STLTEST.ELF");
            if (st && gemini_exe_is_valid(st))
                gemini_exe_load_args(st, 0);
            fs_node_t* fq = fs_find_child(apps, "FREQ.ELF");
            if (fq && gemini_exe_is_valid(fq))
                gemini_exe_load_args(fq, "/README.TXT");
            fs_node_t* ex = fs_find_child(apps, "EXCTEST.ELF");
            if (ex && gemini_exe_is_valid(ex))
                gemini_exe_load_args(ex, 0);
            fs_node_t* stm = fs_find_child(apps, "STREAMTEST.ELF");
            if (stm && gemini_exe_is_valid(stm))
                gemini_exe_load_args(stm, 0);
            fs_node_t* sh = fs_find_child(apps, "SHAREDTEST.ELF");
            if (sh && gemini_exe_is_valid(sh))
                gemini_exe_load_args(sh, 0);
            fs_node_t* tw = fs_find_child(apps, "THROWTEST.ELF");
            if (tw && gemini_exe_is_valid(tw))
                gemini_exe_load_args(tw, 0);
            fs_node_t* sj = fs_find_child(apps, "SJTEST.ELF");
            if (sj && gemini_exe_is_valid(sj))
                gemini_exe_load_args(sj, "--noio");
            fs_node_t* dk = fs_find_child(apps, "DUK.ELF");
            if (dk && gemini_exe_is_valid(dk))
                gemini_exe_load_args(dk, "-e print('JS:'+(6*7)+'_'+Math.sqrt(81)+'_'+[1,2,3].map(function(x){return x*x}).join(','))");
            fs_node_t* sp = fs_find_child(apps, "SPAWNTEST.ELF");
            if (sp && gemini_exe_is_valid(sp))
                gemini_exe_load_args(sp, "");
            fs_node_t* mp = fs_find_child(apps, "MPY.ELF");
            if (mp && gemini_exe_is_valid(mp))
                gemini_exe_load_args(mp, "-e print('PY:'+str(6*7));f=open('/README.TXT');print('FILE:'+str(len(f.read())));f.close()");
            fs_node_t* lu = fs_find_child(apps, "LUA.ELF");
            if (lu && gemini_exe_is_valid(lu))
                // quote-free code: argline is whitespace-split, driver rejoins
                gemini_exe_load_args(lu, "-e local t={} for i=1,5 do t[i]=i*i end print(6*7) print(table.concat(t)) print(math.floor(9.7))");
            // mruby boot test: real mruby VM — arithmetic, string, class,
            // Enumerable#map. Exercises mrblib + gem C inits end to end.
            fs_node_t* rb = fs_find_child(apps, "MRUBY.ELF");
            if (rb && gemini_exe_is_valid(rb))
                gemini_exe_load_args(rb, "/APPS/RBTEST.RB");
            fs_node_t* qj = fs_find_child(apps, "QJS.ELF");
            if (qj && gemini_exe_is_valid(qj))
                gemini_exe_load_args(qj, "-e print('QJS:'+[1,2,3].map(x=>x*x).join('_'))");
            fs_node_t* wm = fs_find_child(apps, "WASM.ELF");
            if (wm && gemini_exe_is_valid(wm))
                gemini_exe_load_args(wm, "test");
            fs_node_t* dn = fs_find_child(apps, "DNA.ELF");
            if (dn && gemini_exe_is_valid(dn))
                gemini_exe_load_args(dn, "SOCKTEST.EXE");
            // C# smoke test: compiled from posix/cs/csdemo.cs against corlib.
            // Runs console output, string ops, exceptions and file reading.
            fs_node_t* dn2 = fs_find_child(apps, "DNA.ELF");
            if (dn2 && gemini_exe_is_valid(dn2))
                gemini_exe_load_args(dn2, "CSDEMO.EXE");
            // C# graphics smoke test: opens a real Gemini window through
            // GeminiOS.dll internal calls (rects/pixels/text/beep/key-poll).
            fs_node_t* dn3 = fs_find_child(apps, "DNA.ELF");
            if (dn3 && gemini_exe_is_valid(dn3))
                gemini_exe_load_args(dn3, "CSGFX.EXE");
            fs_node_t* rs = fs_find_child(apps, "RUSTTEST.ELF");
            if (rs && gemini_exe_is_valid(rs)) {
                gemini_exe_load_args(rs, NULL);
            } else {
                serial_write_string(rs ? "RUST: is_valid failed\r\n"
                                       : "RUST: not in /APPS\r\n");
            }
            fs_node_t* rn = fs_find_child(apps, "RUSTNET.ELF");
            if (rn && gemini_exe_is_valid(rn))
                gemini_exe_load_args(rn, NULL);
            // FPU/SSE context-isolation test: two identical instances
            // timeslice — their f64 checksums must come out bit-identical.
            fs_node_t* fp = fs_find_child(apps, "RUSTFP.ELF");
            if (fp && gemini_exe_is_valid(fp)) {
                gemini_exe_load_args(fp, NULL);
                gemini_exe_load_args(fp, NULL);
            }
            // Kotlin/JS: run the stdlib-inlined bundle through QuickJS.
            fs_node_t* qk = fs_find_child(apps, "QJS.ELF");
            if (qk && gemini_exe_is_valid(qk))
                gemini_exe_load_args(qk, "/APPS/KTTEST.JS");
            // TypeScript graphics smoke test: compiled posix/ts/tsgfx.ts
            // (full typecheck host-side) — window/rects/pixels/text/beep.
            fs_node_t* qt = fs_find_child(apps, "QJS.ELF");
            if (qt && gemini_exe_is_valid(qt))
                gemini_exe_load_args(qt, "/APPS/TSGFX.JS");
            // On-device TypeScript compilation: TSCOMP.JS evals TSSTRIP.JS
            // (type-stripper), strips TSDEMO.TS, writes /APPDATA/TSDEMO.JS,
            // runs it — full compile-and-execute inside the OS.
            fs_node_t* qc = fs_find_child(apps, "QJS.ELF");
            if (qc && gemini_exe_is_valid(qc))
                gemini_exe_load_args(qc, "/APPS/TSCOMP.JS");
            // Dart smoke test: posix/dart/darttest.dart compiled host-side
            // by dart2js (tools/build_dart.py) — plain JS under QuickJS.
            fs_node_t* qd = fs_find_child(apps, "QJS.ELF");
            if (qd && gemini_exe_is_valid(qd))
                gemini_exe_load_args(qd, "/APPS/DARTTEST.JS");
            // Dart graphics + file-IO demo through the gemini JS bridge
            // (posix/dart/_gemini.dart -> dart:js_interop externals).
            fs_node_t* qg = fs_find_child(apps, "QJS.ELF");
            if (qg && gemini_exe_is_valid(qg))
                gemini_exe_load_args(qg, "/APPS/DARTGFX.JS");
            // Zig native-codegen test: posix/zig/zigtest.zig compiled
            // host-side by zig build-obj (x86-windows-gnu COFF) and linked
            // like a C app — real machine code, no interpreter.
            fs_node_t* zg = fs_find_child(apps, "ZIGTEST.ELF");
            if (zg && gemini_exe_is_valid(zg))
                gemini_exe_load_args(zg, NULL);
            else
                serial_write_string(zg ? "ZIG: node found but invalid\r\n"
                                       : "ZIG: ZIGTEST.ELF not in /APPS\r\n");
            // Zig GUI demo: same gemkit int-0x80 surface via Zig inline asm.
            fs_node_t* zg2 = fs_find_child(apps, "ZIGGFX.ELF");
            if (zg2 && gemini_exe_is_valid(zg2))
                gemini_exe_load_args(zg2, NULL);
            // NASM assembly apps: posix/asm/*.asm -> nasm -f win32 ->
            // same crt0/libc link as C apps. Hand-written machine code.
            fs_node_t* at = fs_find_child(apps, "ASMTEST.ELF");
            if (at && gemini_exe_is_valid(at))
                gemini_exe_load_args(at, NULL);
            fs_node_t* ag = fs_find_child(apps, "ASMGFX.ELF");
            if (ag && gemini_exe_is_valid(ag))
                gemini_exe_load_args(ag, NULL);
            // Fortran apps: posix/fortran/*.f90 kernels + same-basename .c
            // drivers (gfortran -m32 COFF objects link like gcc -m32).
            fs_node_t* ftn = fs_find_child(apps, "FTEST.ELF");
            if (ftn && gemini_exe_is_valid(ftn))
                gemini_exe_load_args(ftn, NULL);
            fs_node_t* fgn = fs_find_child(apps, "FORTGFX.ELF");
            if (fgn && gemini_exe_is_valid(fgn))
                gemini_exe_load_args(fgn, NULL);
            // Real PHP 8.4 Zend engine boot test: -t eval self-test.
            fs_node_t* phpn = fs_find_child(apps, "PHP.ELF");
            if (phpn && gemini_exe_is_valid(phpn))
                gemini_exe_load_args(phpn, "-t");
            // Real CPython 3.11 boot test: native port. ONE instance only —
            // PYSCRIPT.PY merged the -t core-type self-tests (two concurrent
            // 4MB+ runtimes pushed the 128MB PMM ceiling into OOM panics).
            fs_node_t* cpy2 = fs_find_child(apps, "PYTHON.ELF");
            if (cpy2 && gemini_exe_is_valid(cpy2))
                gemini_exe_load_args(cpy2, "/APPS/PYSCRIPT.PY");
            // GNU bash boot test: native posix shell, script mode.
            fs_node_t* shx = fs_find_child(apps, "BASH.ELF");
            if (shx && gemini_exe_is_valid(shx))
                gemini_exe_load_args(shx, "/APPS/TEST.SH");
            // pipe/fork/EOF isolation probe for the bash cmdsubst hang.
            fs_node_t* ptx = fs_find_child(apps, "PIPETEST.ELF");
            if (ptx && gemini_exe_is_valid(ptx))
                gemini_exe_load_args(ptx, "");
            // interactive-mode bash driver: pipe-fed bash -i exercising
            // interactive init/prompt/exit plus external command exec.
            fs_node_t* stx = fs_find_child(apps, "SHLTEST.ELF");
            if (stx && gemini_exe_is_valid(stx))
                gemini_exe_load_args(stx, "");
            // readline rig: console-tty bash -i + injected keystrokes.
            fs_node_t* rtx = fs_find_child(apps, "RLTEST.ELF");
            if (rtx && gemini_exe_is_valid(rtx))
                gemini_exe_load_args(rtx, "");
            // TinyGo/WASI: compiled Go module through wasm3.
            fs_node_t* wm2 = fs_find_child(apps, "WASM.ELF");
            if (wm2 && gemini_exe_is_valid(wm2))
                gemini_exe_load_args(wm2, "/APPS/GOTEST.WASM");
            // WASI filesystem test: path_open/readdir/stat/mkdir/rename/unlink.
            fs_node_t* wf = fs_find_child(apps, "WASM.ELF");
            if (wf && gemini_exe_is_valid(wf))
                gemini_exe_load_args(wf, "/APPS/FSTEST.WASM arg1 arg2");
            // Z-machine: run the embedded V3 test story (non-interactive:
            // print + print_num + quit) through ZM.ELF.
            fs_node_t* zm = fs_find_child(apps, "ZM.ELF");
            if (zm && gemini_exe_is_valid(zm))
                gemini_exe_load_args(zm, "/APPS/GAME.Z3");
            // SQLite self-test — create/insert on first boot, "persisted
            // table found" on every later boot (cross-boot persistence).
            fs_node_t* sq = fs_find_child(apps, "SQLITE.ELF");
            if (sq && gemini_exe_is_valid(sq))
                gemini_exe_load_args(sq, NULL);
            // TLS socket API: DNS + TCP connect + BearSSL wrap + HTTPS GET.
            fs_node_t* tt = fs_find_child(apps, "TLSTEST.ELF");
            if (tt && gemini_exe_is_valid(tt))
                gemini_exe_load_args(tt, NULL);
            // POSIX signals: raise/kill/alarm/sigprocmask/SIGSEGV recovery.
            fs_node_t* sg = fs_find_child(apps, "SIGTEST.ELF");
            if (sg && gemini_exe_is_valid(sg))
                gemini_exe_load_args(sg, NULL);
            // Linux i386 compat: statically linked int-0x80 ELF (LTEST.ELF is
            // a NASM-built Linux binary — PT_GNU_STACK marks it is_linux).
            fs_node_t* lt = fs_find_child(apps, "LTEST.ELF");
            if (lt)
                gemini_exe_load_args(lt, NULL);
            else
                serial_write_string("LINUX: LTEST.ELF not in /APPS\r\n");
            // LEXEC: fork + execve + waitpid through the Linux ABI.
            fs_node_t* lx = fs_find_child(apps, "LEXEC.ELF");
            if (lx)
                gemini_exe_load_args(lx, NULL);
            // Static musl busybox (dropped in posix/BUSYBOX.ELF when present).
            fs_node_t* bb = fs_find_child(apps, "BUSYBOX.ELF");
            if (bb) {
                gemini_exe_load_args(bb, "busybox echo bb-alive");
                gemini_exe_load_args(bb, "busybox uname -a");
                gemini_exe_load_args(bb, "busybox cat /APPS/WKEYS.TXT");
                // Multi-process: busybox sh forks, execve's LCHILD, waitpid's.
                gemini_exe_load_args(bb, "busybox sh -c /APPS/LCHILD.ELF");
                // Applet sweep: directory listing, text filters, paging,
                // stat/fstatat paths, sleep+clock paths.
                gemini_exe_load_args(bb, "busybox ls /APPS");
                gemini_exe_load_args(bb, "busybox grep PASS /APPS/WKEYS.TXT");
                gemini_exe_load_args(bb, "busybox wc -l /APPS/WKEYS.TXT");
                gemini_exe_load_args(bb, "busybox head -3 /APPS/WKEYS.TXT");
                gemini_exe_load_args(bb, "busybox tail -2 /APPS/WKEYS.TXT");
                gemini_exe_load_args(bb, "busybox sort /APPS/WKEYS.TXT");
                gemini_exe_load_args(bb, "busybox df /");
                gemini_exe_load_args(bb, "busybox stat /APPS/WKEYS.TXT");
                gemini_exe_load_args(bb, "busybox sleep 0.05");
                gemini_exe_load_args(bb, "busybox date -u -s 0 @1");
                gemini_exe_load_args(bb, "busybox id");
                gemini_exe_load_args(bb, "busybox sh -c \"echo t1 t2 t3 | tr a-z A-Z\"");
            }
            // fork + threads: address-space clone and shared-memory thread.
            fs_node_t* ft = fs_find_child(apps, "FTTEST.ELF");
            if (ft && gemini_exe_is_valid(ft))
                gemini_exe_load_args(ft, NULL);
            // uJ embedded JVM: runs JAVA.PAK (JTest + minimal java.lang RT).
            fs_node_t* jv = fs_find_child(apps, "JVM.ELF");
            if (jv && gemini_exe_is_valid(jv)) {
                gemini_exe_load_args(jv, NULL);
                // Kotlin/JVM: KOTLIN.PAK (ktjvm.kt + kotlin-stub RT) on uJ.
                if (fs_find_child(apps, "KOTLIN.PAK"))
                    gemini_exe_load_args(jv, "/APPS/KOTLIN.PAK");
                // Java graphics smoke test: gemini.os.Gem native window,
                // rects/pixels/text/beep/key-poll (compiled from java/JGfx.java).
                if (fs_find_child(apps, "JGFX.PAK"))
                    gemini_exe_load_args(jv, "/APPS/JGFX.PAK");
            }
            // dosbox: real-mode 8086 .COM/.EXE programs through the shim —
            // our test .COMs, then real third-party DOS binaries (FreeDOS
            // MORE, FreeDOS EDLIN with a scripted input file, TED 1988).
            fs_node_t* db = fs_find_child(apps, "DOSBOX.ELF");
            if (db && gemini_exe_is_valid(db)) {
                gemini_exe_load_args(db, "/APPS/DHELLO.COM");
                gemini_exe_load_args(db, "/APPS/DFILE.COM");
                gemini_exe_load_args(db, "/APPS/DSCR.COM");
                gemini_exe_load_args(db, "/APPS/MORE.EXE D:\\EDCMD.TXT");
                gemini_exe_load_args(db, "/APPS/EDLIN.EXE DOS_OUT.TXT </APPS/EDCMD.TXT");
                gemini_exe_load_args(db, "/APPS/TED.COM D:\\EDCMD.TXT </APPS/EDCMD.TXT");
                // real MS Word 5.5 for DOS — D: maps to /APPS; WKEYS feeds
                // scripted keyboard input, env pathname = D:\WORD.EXE so the
                // stub finds MW.INI/SCREEN.VID on the same drive.
                gemini_exe_load_args(db, "D:\\WORD.EXE </APPS/WKEYS.TXT");
            }
            // winebox: real Windows PE32 console binary — busybox-w32
            fs_node_t* wb = fs_find_child(apps, "WINEBOX.ELF");
            if (wb && gemini_exe_is_valid(wb)) {
                gemini_exe_load_args(wb, "/APPS/BUSYBOX.EXE echo hello-from-win32");
                gemini_exe_load_args(wb, "/APPS/BUSYBOX.EXE uname -a");
                // GUI-subsystem PE: window class + message loop + WM_PAINT
                gemini_exe_load_args(wb, "/APPS/GUITEST.EXE");
                // SEH: fs:[0] chain + fault dispatch + RaiseException
                gemini_exe_load_args(wb, "/APPS/SEHTEST.EXE");
                // CreateThread stress: 8 threads x 20k InterlockedIncrements
                gemini_exe_load_args(wb, "/APPS/THRTEST.EXE");
                // real third-party binary: ReactOS notepad.exe (PE32 GUI)
                gemini_exe_load_args(wb, "/APPS/NOTEPAD.EXE");
                // ReactOS calc.exe: real GUI app + real gmp/mpfr DLLs
                gemini_exe_load_args(wb, "/APPS/CALC.EXE");
                // D+ browser: real third-party FLTK/win32 app + winsock
                gemini_exe_load_args(wb, "/APPS/DPLUS.EXE");
                // real-DLL loading: imports gem_* exports from GEMDLL.DLL
                gemini_exe_load_args(wb, "/APPS/DLLTEST.EXE");
                gemini_exe_load_args(wb, "/APPS/CRTEST.EXE");
                // CreateProcess test: spawns CRTEST.EXE as a child
                // WINEBOX process, waits, verifies exit code 0.
                gemini_exe_load_args(wb, "/APPS/CPTEST.EXE");
                // registry persistence writer: HKCU\software\gtest\magic.
                // REGTEST2 reads it back later (see gaptest_tick) after
                // this process has exited and flushed the hive.
                {
                    extern uint32_t gaptest_reg1_pid;
                    int r1 = gemini_exe_load_args(wb, "/APPS/REGTEST1.EXE");
                    if (r1 > 0) gaptest_reg1_pid = (uint32_t)r1;
                }
                // pipe inheritance: child stdout grafted onto a CreatePipe
                // write end through STARTF_USESTDHANDLES.
                gemini_exe_load_args(wb, "/APPS/PIETEST.EXE");
                // stderr grafting: two pipes, streams must stay separated.
                gemini_exe_load_args(wb, "/APPS/ERRTEST.EXE");
                // system(): busybox-sh script execution (pipe semantics
                // are impossible through the first-token fallback).
                gemini_exe_load_args(wb, "/APPS/SYSTEST.EXE");
            }
            // gsh: pipelines, redirects, builtin threads, external spawn.
            fs_node_t* gs = fs_find_child(apps, "GSH.ELF");
            if (gs && gemini_exe_is_valid(gs))
                gemini_exe_load_args(gs,
                    "-c echo AA ; echo BB | cat ; echo hi > /APPDATA/GT.OUT ; "
                    "cat /APPDATA/GT.OUT ; ver");
            fs_node_t* rnt = fs_find_child(apps, "RENAMETEST.ELF");
            if (rnt && gemini_exe_is_valid(rnt))
                gemini_exe_load_args(rnt, NULL);
            // Taskwarrior functional test: seed a .taskrc (skips the
            // interactive first-run prompt). The add/list/done sequence is
            // driven from the main loop via task_seq_tick — user procs only
            // run when the loop yields, so we can't wait for them here.
            fs_node_t* tk = fs_find_child(apps, "TASK.ELF");
            if (tk && gemini_exe_is_valid(tk)) {
                fs_node_t* appdata = fs_get_appdata();
                if (appdata && !fs_find_child(appdata, ".TASKRC")) {
                    fs_node_t* rc = fs_create_file(appdata, ".taskrc", 128);
                    if (rc && rc->data) {
                        const char* cfg =
                            "data.location=/APPDATA/.task\n"
                            "color=off\n"
                            "confirmation=no\n"
                            "verbose=label,affected,new-id\n";
                        int ci;
                        for (ci = 0; cfg[ci] && ci < 127; ci++) rc->data[ci] = cfg[ci];
                        rc->size = ci;
                        fs_mark_dirty(rc);
                    }
                }
                task_seq_elf = tk;
            }
        }
    }

    // Browser JS pipeline self-test: collects a <script> through the real
    // HTML parser, spawns /APPS/QJS.ELF on it, and dumps the injected output
    // to serial once the child exits (driven from the main loop).
    {
        extern void browser_js_selftest_begin(void);
        browser_js_selftest_begin();
    }

#endif /* GEMINI_BOOT_SELFTESTS */
    // Initialize PC Speaker
    extern void speaker_init(void);
    serial_write_string("Speaker init...\r\n");
    speaker_init();
    serial_write_string("Speaker ok\r\n");
    
    // Initialize graphics mode
    serial_write_string("Graphics init...\r\n");
    vga_print_string("Init graphics...\n");
    if (init_graphics(GRAPHICS_MODE) == 0) {
        serial_write_string("Graphics ok\r\n");
        vga_print_string("Graphics ok\n");
        serial_write_string("gfx: mode ");
        serial_write_hex(get_screen_width());
        serial_write_string("x");
        serial_write_hex(get_screen_height());
        serial_write_string(" pitch=");
        serial_write_hex(get_pitch());
        serial_write_string("\r\n");
        graphics_initialized = 1;

        // Initialize clipboard
        extern void clipboard_init(void);
        serial_write_string("Clipboard init...\r\n");
        clipboard_init();
        serial_write_string("Clipboard initialized\r\n");

#ifdef NETWORK_ENABLED
        serial_write_string("Network init...\r\n");
        if (network_init() != 0) {
            serial_write_string("Network: skipped (no NIC)\r\n");
        } else {
            tls_init();
        }
#endif

        // Initialize desktop environment
        serial_write_string("Desktop init...\r\n");
        init_desktop();
#ifdef NETWORK_ENABLED
        if (network_is_ready()) { extern void dhcp_load_persistent(void); dhcp_load_persistent(); }
#endif
        serial_write_string("Desktop ok\r\n");

        serial_write_string("Mouse init...\r\n");
        if (init_mouse() == 0) {
            serial_write_string("Mouse ok\r\n");
            serial_write_string("Enable mouse IRQ...\r\n");
            enable_mouse_irq();
            serial_write_string("Mouse IRQ enabled\r\n");
        } else {
            serial_write_string("Mouse skipped\r\n");
        }
    } else {
        serial_write_string("Graphics failed\r\n");
        vga_print_string("Graphics failed\n");
    }

    // Enable interrupts now that everything is initialized
    serial_write_string("Enabling interrupts...\r\n");
    __asm__ volatile("sti");
    serial_write_string("Interrupts enabled\r\n");
    
    serial_write_string("Enable Timer IRQ...\r\n");
    // Program PIT channel 0 in rate-generator mode. Keep the legacy clock
    // and scheduler on their original 65536-input-cycle period.
    __asm__ volatile("cli" ::: "memory");
    port_byte_out(0x43, 0x34);
    port_byte_out(0x40, PIT_FRAME_DIVISOR & 0xFFu);
    port_byte_out(0x40, (PIT_FRAME_DIVISOR >> 8) & 0xFFu);
    irq_clear_mask(0);
    __asm__ volatile("sti" ::: "memory");
    serial_write_string("Timer ok\r\n");
    
    serial_write_string("Enable Mouse IRQ...\r\n");
    serial_write_string("Mouse IRQ ok\r\n");
    // Diagnostic: print PIC masks right after enabling mouse IRQ
    serial_write_string("PIC masks after enable pic1=");
    serial_write_hex((uint32_t)port_byte_in(0x21));
    serial_write_string(" pic2=");
    serial_write_hex((uint32_t)port_byte_in(0xA1));
    serial_write_string("\r\n");
    
    serial_write_string("==================================\r\n");
    serial_write_string("Kernel initialization complete!\r\n");
    serial_write_string("==================================\r\n");

#ifdef NETWORK_ENABLED
    if (network_is_ready()) {
        network_config_t ncfg;
        network_get_config(&ncfg);
        network_ping(ncfg.gateway);
    }
#endif
    
    // Request initial full GUI render so wallpaper and desktop appear
    gui_request_full_redraw();

    // Main GUI loop
    while (1) {
        // Poll for mouse data (since IRQ might not be working)
        poll_mouse();
        
        // Poll for keyboard data and route to active window
        poll_keyboard();

#ifdef NETWORK_ENABLED
        // Poll network to process received packets (ARP, ICMP, TCP, etc.)
        network_poll();
#endif
        
        // Update games (Pong and Geometry Dash need automatic movement)
        update_games();
        
        // Autosave editor buffers periodically
        process_autosave();

#ifdef NETWORK_ENABLED
        network_poll();
        desktop_network_tick();
        browser_tick();
#endif

        // Update visual effects on clock or pointer changes.
        static uint32_t effect_tick = 0xFFFFFFFFu;
        static int32_t effect_x = -1, effect_y = -1;
        if (graphics_initialized && (effect_tick != frame_clock_ticks || effect_x != mouse_x || effect_y != mouse_y)) {
            __asm__ volatile("cli" ::: "memory");
            effect_tick = frame_clock_ticks; effect_x = mouse_x; effect_y = mouse_y;
            desktop_effects_tick(effect_tick, (uint32_t)effect_x, (uint32_t)effect_y);
            __asm__ volatile("sti" ::: "memory");
        }
        // Coalesce damage and cursor movement until the next presentation
        // slot. Input, networking and processes continue to run between slots.
        if (graphics_initialized && (gui_redraw_requested || mouse_move_pending) &&
            frame_pacer_ready(&desktop_pacer, frame_clock_ticks)) {
            if (gui_redraw_requested) {
                // Claim the request before drawing; IRQ requests during the
                // redraw remain pending for the following frame.
                __asm__ volatile("cli" ::: "memory");
                gui_redraw_requested = 0;
                __asm__ volatile("sti" ::: "memory");
#if GEMINI_COMPOSITOR_STATS
                uint64_t compstat_start = compstat_read_cycles();
#endif
                begin_gui_redraw();
                process_pending_redraw();
                end_gui_redraw();
#if GEMINI_COMPOSITOR_STATS
                {
                    uint64_t elapsed = compstat_read_cycles() - compstat_start;
                    uint32_t stat_frames, stat_regions, stat_pixels;
                    gui_get_compositor_stats(&stat_frames, &stat_regions, &stat_pixels);
                    serial_write_string("COMPSTAT:frame cycles=");
                    compstat_write_hex64(elapsed);
                    serial_write_string(" frames=");
                    compstat_write_hex32(stat_frames);
                    serial_write_string(" regions=");
                    compstat_write_hex32(stat_regions);
                    serial_write_string(" pixels=");
                    compstat_write_hex32(stat_pixels);
                    serial_write_string(" tick=");
                    compstat_write_hex32(frame_clock_ticks);
                    serial_write_string("\r\n");
                }
#endif
                // Match the cursor position actually saved by the renderer.
                __asm__ volatile("cli" ::: "memory");
                uint32_t cx, cy;
                gui_get_cursor_position(&cx, &cy);
                mouse_last_shown_x = (int32_t)cx;
                mouse_last_shown_y = (int32_t)cy;
                mouse_move_pending = (mouse_x != (int32_t)cx || mouse_y != (int32_t)cy);
                __asm__ volatile("sti" ::: "memory");
            } else {
                service_pending_mouse_cursor();
            }
            frame_pacer_presented(&desktop_pacer, frame_clock_ticks);
        }

#if GEMINI_BOOT_SELFTESTS
        // Drive the Taskwarrior add/list/done sequence.
        task_seq_tick();

        // Drive the browser JS self-test (spawn -> collect -> serial dump).
        {
            extern void browser_js_selftest_tick(void);
            browser_js_selftest_tick();
        }

#endif /* GEMINI_BOOT_SELFTESTS */
#ifdef NETWORK_ENABLED
        appget_tick();
        store_tick();
#if GEMINI_BOOT_SELFTESTS
        // Drive the boot-only installation and toolchain tests.
        netinstall_tick();
        pkginstall_tick();
        tcctest_tick();
        gaptest_tick();
#endif /* GEMINI_BOOT_SELFTESTS */
#endif

        // Cooperatively run any ready processes (user apps included).
        uint32_t yield_num = SYS_PROCESS_YIELD;
        __asm__ volatile("int $0x80" : "+a"(yield_num) : : "ecx", "edx", "ebx", "esi", "edi", "memory");

        // Busy wait instead of hlt to avoid potential triple-fault on interrupt wake
        for (volatile int i = 0; i < 1000; i++);
        // Record that we've completed a main-loop iteration
        main_loop_last_tick = timer_ticks;
        // Heartbeat: low-frequency status to detect freezes (every ~1000 ticks)
        if ((uint32_t)(timer_ticks - mouse_heartbeat_last_tick) >= 1000) {
            serial_write_string("KERNEL: heartbeat\r\n");
            mouse_heartbeat_last_tick = timer_ticks;
        }
    }
}
