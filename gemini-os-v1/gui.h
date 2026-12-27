#ifndef GUI_H
#define GUI_H

#include <stdint.h>
#include "isr.h"
#include "fs.h"

// Graphics modes
#define VGA_TEXT_MODE 0x03
#define VESA_1024x768 0x118

// Colors (RGB 8:8:8 format)
#define COLOR_BLACK        0x000000
#define COLOR_WHITE        0xFFFFFF
#define COLOR_GRAY         0x808080
#define COLOR_LIGHT_GRAY   0xC0C0C0
#define COLOR_DARK_GRAY    0x404040
#define COLOR_BLUE         0x0000FF
#define COLOR_LIGHT_BLUE   0xADD8E6
#define COLOR_DARK_BLUE    0x000080
#define COLOR_GREEN        0x00FF00
#define COLOR_RED          0xFF0000
#define COLOR_YELLOW       0xFFFF00

// Window management
#define MAX_WINDOWS 16
#define TITLE_BAR_HEIGHT 20
#define BORDER_WIDTH 2

#define WINDOW_TYPE_GENERIC  0
#define WINDOW_TYPE_EXPLORER 1
#define WINDOW_TYPE_EDITOR   2
#define WINDOW_TYPE_TERMINAL 3
#define WINDOW_TYPE_CALCULATOR 4
#define WINDOW_TYPE_NOTEPAD 5
#define WINDOW_TYPE_SOUND_TEST 6
#define WINDOW_TYPE_SNAKE 7
#define WINDOW_TYPE_PONG 8
#define WINDOW_TYPE_GEOMETRY_DASH 9
#define WINDOW_TYPE_INSTALLER 10
#define WINDOW_TYPE_TASK_MANAGER 11
#define WINDOW_TYPE_SETTINGS 12
#define WINDOW_TYPE_FILE_DIALOG 13
#define WINDOW_TYPE_CONFIRM_DIALOG 14
#define WINDOW_TYPE_PROPERTIES_DIALOG 15
#define WINDOW_TYPE_LOG_VIEWER 16
#define WINDOW_TYPE_BROWSER 17
#define WINDOW_TYPE_CONSOLE 18   // read-only stdout console for launched apps

#define CLOSE_BUTTON_SIZE 16
#define CLOSE_BUTTON_MARGIN 2
#define MAXIMIZE_BUTTON_OFFSET 20
#define MINIMIZE_BUTTON_OFFSET 40

// Event record delivered to user-space apps via SYS_INPUT_POLL.
typedef struct {
    uint32_t type;  // 1=KEY (d0=char), 2=MOUSE_CLICK (d0=x, d1=y, d2=button), 3=RESIZE (d0=w, d1=h)
                    // 4=DOWN 5=UP 6=MOVE 7=DBLCLK (d0=x, d1=y, d2=btn/buttons)
    uint32_t d0, d1, d2;
} app_event_t;

#define APP_EVT_NONE        0
#define APP_EVT_KEY         1
#define APP_EVT_MOUSE_CLICK 2
#define APP_EVT_RESIZE      3
#define APP_EVT_MOUSE_DOWN  4
#define APP_EVT_MOUSE_UP    5
#define APP_EVT_MOUSE_MOVE  6
#define APP_EVT_MOUSE_DBLCLK 7

#define WIN_EVENT_QUEUE_SIZE 16

typedef struct window_t {
    uint32_t x, y;
    uint32_t width, height;
    char title[32];
    uint32_t* framebuffer;
    uint8_t visible;
    uint8_t focused;
    uint8_t minimized;
    uint8_t maximized;
    uint8_t dirty;              // 1 = needs blit (avoid full-desktop flash)
    uint32_t type;
    void* data;
    uint32_t data_pages;        // PMM pages backing ->data (0 = none); needed
                                // because state structs exceed one page
    void (*on_resize)(struct window_t*);
    uint32_t last_click_tick;
    // For restoration after maximize
    uint32_t old_x, old_y, old_width, old_height;
    // For memory safety
    uint32_t allocated_width, allocated_height;
    uint32_t stride;
    uint32_t owner_pid;         // PID of the process that created it (0 = kernel)
    uint8_t slot_used;          // 1 while this pool slot is a live window
    uint16_t generation;        // bumped on each slot reuse (stale-handle check)
    // Pending input events for user-space apps (ring buffer)
    app_event_t ev_queue[WIN_EVENT_QUEUE_SIZE];
    uint16_t ev_head;
    uint16_t ev_tail;
} window_t;

typedef struct installer_state {
    uint8_t target_drive;
    uint8_t copying;
    uint8_t completed;
    uint8_t error;
    uint32_t current_lba;
    uint32_t total_sectors;
    uint32_t copied_sectors;
    uint32_t error_lba;
    uint8_t error_code;
} installer_state_t;

typedef struct task_manager_state {
    int selected_row;
} task_manager_state_t;

typedef struct control_panel_state {
    int selected_tab; // 0=System Info, 1=Mouse, 2=Sound, 3=Display
    int mouse_speed; // 1-10
    int volume; // 0-100
    int startup_app; // 0=none, 1=terminal, 2=editor, 3=explorer, etc.
    // Time & display preferences
    int timezone_offset_minutes; // minutes from UTC (e.g. +330)
    int time_24h; // 1 = 24-hour format, 0 = 12-hour format
    // Display resolution (width x height)
    int resolution_width;
    int resolution_height;
    uint32_t net_ip;
    uint32_t net_gateway;
    uint32_t net_dns;
} control_panel_state_t;

typedef struct log_viewer_state {
    int scroll;
} log_viewer_state_t;

typedef struct file_dialog_state {
    int mode; // 0=open, 1=save
    int selected_index;
    uint32_t overwrite_handle; // zero until the user confirms an existing file
    char filename[32];
    char current_path[128];
    fs_node_t* current_dir;
} file_dialog_state_t;

typedef struct confirm_dialog_state {
    char message[128];
    int result; // 0=pending, 1=yes, 2=no
    uint32_t launch_handle; // nonzero for a network permission prompt
    uint32_t delete_handle;
} confirm_dialog_state_t;

typedef struct properties_dialog_state {
    fs_node_t* node;
} properties_dialog_state_t;

// Clipboard system
#define CLIPBOARD_MAX_SIZE 4096
typedef struct {
    char data[CLIPBOARD_MAX_SIZE];
    uint32_t size;
    uint32_t valid;
} clipboard_t;

void clipboard_init(void);
void clipboard_copy(const char* text, uint32_t len);
void clipboard_paste(char* buffer, uint32_t max_len);
uint32_t clipboard_get_size(void);
void clipboard_clear(void);

void reallocate_window_buffer(window_t* win, uint32_t new_w, uint32_t new_h);

// Z-ordered pointers into a fixed window pool; struct addresses never move
// so window_t* stays stable for a window's whole lifetime.
extern window_t* windows[MAX_WINDOWS];
extern int window_count;

// Opaque handle for ring-3 callers: (slot_index << 16) | generation.
uint32_t gui_window_handle(window_t* win);

// Allocate zeroed, size-tracked per-window state (replaces raw pmm_alloc_page
// at window->data sites so oversized state structs and destroy-time frees
// stay correct).
void* gui_alloc_window_data(window_t* win, uint32_t bytes);

typedef struct {
    uint32_t x, y;
    uint8_t buttons;
    uint8_t visible;
} mouse_t;

// Graphics functions
int init_graphics(uint16_t mode);
void set_pixel(uint32_t x, uint32_t y, uint32_t color);
void draw_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void draw_char(uint32_t x, uint32_t y, char c, uint32_t color);
void draw_string(uint32_t x, uint32_t y, const char* str, uint32_t color);
// Desktop chrome text uses an 8-pixel advance and 12-pixel height.
void draw_ui_string(uint32_t x, uint32_t y, const char* str, uint32_t color, uint32_t max_width);
void gui_prepare_window(window_t* win);
void set_clip_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
void clear_clip_rect();
// Screen-space clipping and buffered presentation for the desktop compositor.
#ifndef GEMINI_COMPOSITOR_STATS
#define GEMINI_COMPOSITOR_STATS 0
#endif
int gui_clip_bounds(uint32_t *x0, uint32_t *y0, uint32_t *x1, uint32_t *y1);
int gui_point_visible(uint32_t x, uint32_t y);
uint8_t* gui_render_buffer(void);
void gui_present_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
#if GEMINI_COMPOSITOR_STATS
void gui_get_compositor_stats(uint32_t *frames, uint32_t *regions, uint32_t *pixels);
#endif
void gui_request_damage(uint32_t x, uint32_t y, uint32_t w, uint32_t h);

// Window functions
window_t* create_window(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const char* title);
void draw_window(window_t* win);
void close_window(window_t* win);
void bring_to_front(window_t* win);
void destroy_window(window_t* win);
// Destroy every window owned by the given process (called on process exit).
void gui_close_process_windows(uint32_t pid);
// Return the window_t* if ptr is a live window handle, else NULL.
window_t* gui_validate_window(void* ptr);
// Enqueue/pop an input event for an app-owned window. push drops the oldest
// event when the queue is full. pop returns 1 if an event was copied out.
void gui_push_event(window_t* win, uint32_t type, uint32_t d0, uint32_t d1, uint32_t d2);
void gui_push_move_event(window_t* win, uint32_t x, uint32_t y, uint32_t buttons);
int  gui_pop_event(window_t* win, app_event_t* out);

// Window internal drawing (targets win->framebuffer)
void win_set_pixel(window_t* win, uint32_t x, uint32_t y, uint32_t color);
void win_fill_rect(window_t* win, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void win_blit_pixels(window_t* win, int32_t x, int32_t y, uint32_t w, uint32_t h,
                     const uint32_t* src);
void win_read_pixels(window_t* win, int32_t x, int32_t y, uint32_t w, uint32_t h,
                     uint32_t* dst);
void win_draw_rect(window_t* win, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void win_draw_string(window_t* win, uint32_t x, uint32_t y, const char* str, uint32_t color);

// Application specific handlers (implemented in desktop.c)
// Application specific handlers (implemented in desktop.c)
void terminal_input_char(window_t* win, char c);
void editor_input_char(window_t* win, char c);
void explorer_input_char(window_t* win, char c);
void file_dialog_input_char(window_t* win, char c);
void calculator_input_char(window_t* win, char c);
void notepad_input_char(window_t* win, char c);
void draw_installer_ui(window_t* win);
void draw_task_manager_ui(window_t* win);
void draw_control_panel_ui(window_t* win);
void draw_log_viewer_ui(window_t* win);
void draw_file_dialog_ui(window_t* win);
void draw_confirm_dialog_ui(window_t* win);
void draw_properties_dialog_ui(window_t* win);


// Mouse functions
int init_mouse();
void handle_mouse_packet(uint8_t packet[3]);
void draw_mouse();
void move_mouse_cursor(uint32_t old_x, uint32_t old_y, uint32_t new_x, uint32_t new_y);
void hide_mouse_cursor();
void refresh_mouse_cursor();
void gui_blend_black_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t alpha);
void gui_draw_window_preview(const uint32_t *src, uint32_t sw, uint32_t sh,
                             const char *title, uint32_t x, uint32_t y, uint32_t w, uint32_t h);
void gui_request_window_damage(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
int desktop_hover_matches(uint32_t x, uint32_t y);
void gui_get_cursor_position(uint32_t *x, uint32_t *y);
void begin_gui_redraw();
void end_gui_redraw();
uint8_t gui_redraw_active();

// Light vs full redraw: typing/tabs update windows only; close/move restores wallpaper.
void gui_request_full_redraw(void);
void gui_refocus_topmost(window_t* excluded);
void gui_request_window_redraw(window_t* win);
void gui_request_taskbar_redraw(void);

// GUI event handlers
void gui_mouse_handler(registers_t* regs);
void gui_keyboard_handler(registers_t* regs);

// Desktop functions
void draw_desktop();
void draw_wallpaper_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
void draw_windows();
void draw_taskbar();
void draw_start_menu();

#endif
