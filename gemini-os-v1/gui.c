#include "gui.h"
#include "app_store.h"
#include "desktop_polish.h"
#include "pixel_blit.h"
#include "ui_font.h"
#include "vesa.h"
#include "util.h"
#include "mouse.h"
#include "pmm.h"
#include "process.h"
#include "browser.h"
#include "network.h"
#include <string.h>

// Defined in kernel.c: set whenever any window content changes so the main
// loop repaints (covers ring-3 apps drawing via syscalls too).
extern volatile uint8_t gui_redraw_requested;

// Global clipboard
static clipboard_t g_clipboard = {0};

void clipboard_init(void) {
    util_memset(&g_clipboard, 0, sizeof(clipboard_t));
    g_clipboard.valid = 0;
}

void clipboard_copy(const char* text, uint32_t len) {
    if (!text || len == 0 || len >= CLIPBOARD_MAX_SIZE) return;
    
    util_memset(g_clipboard.data, 0, CLIPBOARD_MAX_SIZE);
    for (uint32_t i = 0; i < len && i < CLIPBOARD_MAX_SIZE - 1; i++) {
        g_clipboard.data[i] = text[i];
    }
    g_clipboard.size = len;
    g_clipboard.valid = 1;
}

void clipboard_paste(char* buffer, uint32_t max_len) {
    if (!buffer || max_len == 0 || !g_clipboard.valid) return;
    
    uint32_t copy_len = (g_clipboard.size < max_len) ? g_clipboard.size : max_len - 1;
    for (uint32_t i = 0; i < copy_len; i++) {
        buffer[i] = g_clipboard.data[i];
    }
    buffer[copy_len] = '\0';
}

uint32_t clipboard_get_size(void) {
    return g_clipboard.valid ? g_clipboard.size : 0;
}

void clipboard_clear(void) {
    util_memset(g_clipboard.data, 0, CLIPBOARD_MAX_SIZE);
    g_clipboard.size = 0;
    g_clipboard.valid = 0;
}

// Calculator state
typedef struct {
    char display[32];
    int display_len;
    int value;
    int operand;
    char operation;
    int new_input;
    char history[4][32];
    int history_count;
} calculator_state_t;

static void calculator_push_history(calculator_state_t* calc, const char* line) {
    if (!calc || !line || !line[0]) return;
    for (int i = 3; i > 0; i--) {
        util_strlcpy(calc->history[i], calc->history[i - 1], 32);
    }
    util_strlcpy(calc->history[0], line, 32);
    if (calc->history_count < 4) calc->history_count++;
}

// Sound test state (defined in desktop.c)
typedef struct {
    int selected_tone;
} sound_test_state_t;

// Snake game state (defined in desktop.c)
typedef struct {
    int snake_x[100];
    int snake_y[100];
    int snake_length;
    int direction;
    int food_x;
    int food_y;
    int game_over;
    int score;
    int running;
} snake_state_t;

// Pong game state (defined in desktop.c)
typedef struct {
    int paddle1_y;
    int paddle2_y;
    int ball_x;
    int ball_y;
    int ball_dx;
    int ball_dy;
    int score1;
    int score2;
    int game_over;
    int running;
} pong_state_t;

// Geometry Dash game state (defined in desktop.c)
typedef struct {
    int player_x;
    int player_y;
    int player_dy;
    int jumping;
    int obstacles[10];
    int obstacle_count;
    int score;
    int game_over;
    int running;
} geometry_dash_state_t;

// Forward declarations
void calculator_input_char(window_t* win, char c);
void draw_calculator_ui(window_t* win);
void draw_sound_test_ui(window_t* win);
void draw_snake_ui(window_t* win);
void draw_pong_ui(window_t* win);
void draw_geometry_dash_ui(window_t* win);
void draw_task_manager_ui(window_t* win);
void draw_control_panel_ui(window_t* win);
void draw_log_viewer_ui(window_t* win);
void draw_file_dialog_ui(window_t* win);
void draw_confirm_dialog_ui(window_t* win);
void draw_properties_dialog_ui(window_t* win);

// Global graphics state
static uint8_t* framebuffer = 0;
static uint8_t* display_buffer = 0;
static uint8_t* render_buffer = 0;
static uint32_t clip_x0, clip_y0, clip_x1, clip_y1;
static uint8_t clip_enabled;
static uint32_t screen_width = 0;
static uint32_t screen_height = 0;

// Window management. Window structs live in a fixed pool (win_storage) so a
// window_t* never changes meaning; windows[] only holds z-ordered pointers.
static window_t win_storage[MAX_WINDOWS];
window_t* windows[MAX_WINDOWS];
int window_count = 0;
static uint16_t next_window_gen = 0;

// 11x19 arrow cursor: black outline mask + deep-gray fill mask.
// Bit 10 = column 0 (MSB-first), one uint16_t per row.
static const uint16_t mouse_cursor_outline[19] = {
    0x400, 0x600, 0x500, 0x480,
    0x440, 0x420, 0x410, 0x408,
    0x404, 0x402, 0x401, 0x41F,
    0x490, 0x548, 0x648, 0x424,
    0x012, 0x014, 0x008
};
static const uint16_t mouse_cursor_fill[19] = {
    0x000, 0x000, 0x200, 0x300,
    0x380, 0x3C0, 0x3E0, 0x3F0,
    0x3F8, 0x3FC, 0x3FE, 0x3E0,
    0x360, 0x230, 0x030, 0x018,
    0x00C, 0x008, 0x000
};

#define CURSOR_W 11
#define CURSOR_H 19
#define CURSOR_BIT(x) (0x400u >> (x))

// These variables are shared between IRQ handlers and the main loop
static volatile uint8_t mouse_cursor_visible = 0;
static volatile uint32_t saved_cursor_x = 0;
static volatile uint32_t saved_cursor_y = 0;
static volatile uint32_t background_saved_x = 0;
static volatile uint32_t background_saved_y = 0;
static uint8_t mouse_underlay[CURSOR_W * CURSOR_H * 4];
static volatile uint8_t gui_redraw_in_progress = 0;
static volatile uint8_t mouse_refresh_pending = 0;
static volatile uint8_t mouse_cursor_background_valid = 0;
static volatile uint8_t mouse_cursor_drawn_this_cycle = 0;

// Font data (8x8 monochrome font)
// Use standard array initialization to ensure all characters are properly defined
static const uint8_t font[256][8] = {
    [' '] = {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
    ['!'] = {0x18,0x18,0x18,0x18,0x18,0x00,0x18,0x00},
    ['"'] = {0x36,0x36,0x00,0x00,0x00,0x00,0x00,0x00},
    ['#'] = {0x24,0x24,0x7E,0x24,0x7E,0x24,0x24,0x00},
    ['$'] = {0x3C,0x62,0x60,0x3C,0x06,0x66,0x3C,0x00},
    ['%'] = {0x62,0x64,0x08,0x10,0x26,0x46,0x00,0x00},
    ['&'] = {0x3C,0x46,0x3C,0x1A,0x66,0x66,0x3B,0x00},
    ['\''] = {0x06,0x06,0x03,0x00,0x00,0x00,0x00,0x00},
    ['('] = {0x08,0x10,0x20,0x20,0x20,0x10,0x08,0x00},
    [')'] = {0x20,0x10,0x08,0x08,0x08,0x10,0x20,0x00},
    ['*'] = {0x00,0x24,0x18,0x7E,0x18,0x24,0x00,0x00},
    ['+'] = {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00},
    [','] = {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30},
    ['-'] = {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00},
    ['.'] = {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00},
    ['/'] = {0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x00},
    ['0'] = {0x3C,0x46,0x4A,0x52,0x62,0x46,0x3C,0x00},
    ['1'] = {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00},
    ['2'] = {0x3C,0x42,0x02,0x0C,0x30,0x40,0x7E,0x00},
    ['3'] = {0x3C,0x42,0x02,0x1C,0x02,0x42,0x3C,0x00},
    ['4'] = {0x0C,0x14,0x24,0x44,0x7E,0x04,0x04,0x00},
    ['5'] = {0x7E,0x40,0x7C,0x02,0x02,0x42,0x3C,0x00},
    ['6'] = {0x3C,0x40,0x7C,0x42,0x42,0x42,0x3C,0x00},
    ['7'] = {0x7E,0x02,0x04,0x08,0x10,0x10,0x10,0x00},
    ['8'] = {0x3C,0x42,0x42,0x3C,0x42,0x42,0x3C,0x00},
    ['9'] = {0x3C,0x42,0x42,0x3E,0x02,0x42,0x3C,0x00},
    [':'] = {0x00,0x00,0x18,0x18,0x00,0x18,0x18,0x00},
    [';'] = {0x00,0x00,0x18,0x18,0x00,0x18,0x18,0x30},
    ['<'] = {0x06,0x18,0x60,0x60,0x18,0x06,0x00,0x00},
    ['='] = {0x00,0x00,0x7E,0x00,0x7E,0x00,0x00,0x00},
    ['>'] = {0x60,0x18,0x06,0x06,0x18,0x60,0x00,0x00},
    ['?'] = {0x3C,0x42,0x02,0x04,0x08,0x00,0x08,0x00},
    ['@'] = {0x3C,0x46,0x4A,0x52,0x5E,0x40,0x3C,0x00},
    ['A'] = {0x18,0x24,0x42,0x7E,0x42,0x42,0x42,0x00},
    ['B'] = {0x7C,0x42,0x42,0x7C,0x42,0x42,0x7C,0x00},
    ['C'] = {0x3C,0x42,0x40,0x40,0x40,0x42,0x3C,0x00},
    ['D'] = {0x78,0x44,0x42,0x42,0x42,0x44,0x78,0x00},
    ['E'] = {0x7E,0x40,0x40,0x7C,0x40,0x40,0x7E,0x00},
    ['F'] = {0x7E,0x40,0x40,0x7C,0x40,0x40,0x40,0x00},
    ['G'] = {0x3C,0x42,0x40,0x4E,0x42,0x42,0x3C,0x00},
    ['H'] = {0x42,0x42,0x42,0x7E,0x42,0x42,0x42,0x00},
    ['I'] = {0x7E,0x18,0x18,0x18,0x18,0x18,0x7E,0x00},
    ['J'] = {0x1E,0x04,0x04,0x04,0x44,0x44,0x38,0x00},
    ['K'] = {0x42,0x44,0x48,0x70,0x48,0x44,0x42,0x00},
    ['L'] = {0x40,0x40,0x40,0x40,0x40,0x40,0x7E,0x00},
    ['M'] = {0x42,0x66,0x5A,0x5A,0x42,0x42,0x42,0x00},
    ['N'] = {0x42,0x62,0x52,0x4A,0x46,0x42,0x42,0x00},
    ['O'] = {0x3C,0x42,0x42,0x42,0x42,0x42,0x3C,0x00},
    ['P'] = {0x7C,0x42,0x42,0x7C,0x40,0x40,0x40,0x00},
    ['Q'] = {0x3C,0x42,0x42,0x42,0x4A,0x44,0x3A,0x00},
    ['R'] = {0x7C,0x42,0x42,0x7C,0x48,0x44,0x42,0x00},
    ['S'] = {0x3C,0x42,0x40,0x3C,0x02,0x42,0x3C,0x00},
    ['T'] = {0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x00},
    ['U'] = {0x42,0x42,0x42,0x42,0x42,0x42,0x3C,0x00},
    ['V'] = {0x42,0x42,0x42,0x42,0x42,0x24,0x18,0x00},
    ['W'] = {0x42,0x42,0x42,0x5A,0x5A,0x66,0x42,0x00},
    ['X'] = {0x42,0x42,0x24,0x18,0x24,0x42,0x42,0x00},
    ['Y'] = {0x42,0x42,0x24,0x18,0x18,0x18,0x18,0x00},
    ['Z'] = {0x7E,0x02,0x04,0x08,0x10,0x20,0x7E,0x00},
    ['['] = {0x3C,0x20,0x20,0x20,0x20,0x20,0x3C,0x00},
    ['\\']= {0x40,0x20,0x10,0x08,0x04,0x02,0x01,0x00},
    [']'] = {0x3C,0x04,0x04,0x04,0x04,0x04,0x3C,0x00},
    ['^'] = {0x08,0x14,0x22,0x00,0x00,0x00,0x00,0x00},
    ['_'] = {0x00,0x00,0x00,0x00,0x00,0x00,0x7E,0x00},
    ['`'] = {0x10,0x08,0x00,0x00,0x00,0x00,0x00,0x00},
    ['a'] = {0x00,0x00,0x3C,0x02,0x3E,0x42,0x3E,0x00},
    ['b'] = {0x40,0x40,0x7C,0x42,0x42,0x42,0x7C,0x00},
    ['c'] = {0x00,0x00,0x3C,0x42,0x40,0x42,0x3C,0x00},
    ['d'] = {0x02,0x02,0x3E,0x42,0x42,0x42,0x3E,0x00},
    ['e'] = {0x00,0x00,0x3C,0x42,0x7E,0x40,0x3C,0x00},
    ['f'] = {0x0C,0x12,0x10,0x7C,0x10,0x10,0x10,0x00},
    ['g'] = {0x00,0x00,0x3E,0x42,0x42,0x3E,0x02,0x3C},
    ['h'] = {0x40,0x40,0x7C,0x42,0x42,0x42,0x42,0x00},
    ['i'] = {0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00},
    ['j'] = {0x04,0x00,0x04,0x04,0x04,0x44,0x44,0x38},
    ['k'] = {0x40,0x40,0x44,0x48,0x70,0x48,0x44,0x00},
    ['l'] = {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00},
    ['m'] = {0x00,0x00,0x76,0x49,0x49,0x49,0x49,0x00},
    ['n'] = {0x00,0x00,0x7C,0x42,0x42,0x42,0x42,0x00},
    ['o'] = {0x00,0x00,0x3C,0x42,0x42,0x42,0x3C,0x00},
    ['p'] = {0x00,0x00,0x7C,0x42,0x42,0x7C,0x40,0x40},
    ['q'] = {0x00,0x00,0x3E,0x42,0x42,0x3E,0x02,0x02},
    ['r'] = {0x00,0x00,0x5C,0x62,0x40,0x40,0x40,0x00},
    ['s'] = {0x00,0x00,0x3E,0x40,0x3C,0x02,0x7C,0x00},
    ['t'] = {0x10,0x10,0x7C,0x10,0x10,0x12,0x0C,0x00},
    ['u'] = {0x00,0x00,0x42,0x42,0x42,0x42,0x3E,0x00},
    ['v'] = {0x00,0x00,0x42,0x42,0x42,0x24,0x18,0x00},
    ['w'] = {0x00,0x00,0x42,0x42,0x5A,0x66,0x42,0x00},
    ['x'] = {0x00,0x00,0x42,0x24,0x18,0x24,0x42,0x00},
    ['y'] = {0x00,0x00,0x42,0x42,0x42,0x3E,0x02,0x3C},
    ['z'] = {0x00,0x00,0x7E,0x04,0x18,0x20,0x7E,0x00},
    ['{'] = {0x0E,0x10,0x10,0x70,0x10,0x10,0x0E,0x00},
    ['|'] = {0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x00},
    ['}'] = {0x70,0x10,0x10,0x0E,0x10,0x10,0x70,0x00},
    ['~'] = {0x00,0x00,0x32,0x4C,0x00,0x00,0x00,0x00},
};

int init_graphics(uint16_t mode) {
    serial_write_string("gfx: enter\r\n");

    // Initialize VESA info (bootloader should have already set mode)
    if (vbe_set_mode(mode) != 0) {
        serial_write_string("gfx: vbe fail\r\n");
        return -1;
    }
    serial_write_string("gfx: vbe ok\r\n");

    // Get framebuffer information
    framebuffer = (uint8_t*)get_framebuffer();
    display_buffer = framebuffer;
    screen_width = get_screen_width();
    screen_height = get_screen_height();

    if (!framebuffer || screen_width == 0 || screen_height == 0) {
        serial_write_string("gfx: fb invalid\r\n");
        return -1;
    }
    serial_write_string("gfx: fb ready\r\n");

    // A same-format back buffer keeps intermediate drawing off the display.
    // Fall back to the display buffer if contiguous memory is unavailable.
    uint32_t pitch = get_pitch();
    if (pitch && screen_height <= (0xFFFFFFFFu - PAGE_SIZE + 1) / pitch) {
        uint32_t pages = (pitch * screen_height + PAGE_SIZE - 1) / PAGE_SIZE;
        render_buffer = (uint8_t*)pmm_alloc_pages(pages);
    }
    serial_write_string(render_buffer ? "gfx: buffered compositor ready\r\n" :
                                        "gfx: direct compositor fallback\r\n");
    if (!render_buffer) vbe_bga_pageflip_disable();

    // Clear screen to desktop color
    serial_write_string("gfx: clear start\r\n");
    fill_rect(0, 0, screen_width, screen_height, COLOR_LIGHT_BLUE);
    serial_write_string("gfx: clear ok\r\n");

    return 0;
}

// Bounds are half-open and clipped without overflowing x + width.
void set_clip_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    clip_enabled = 1;
    clip_x0 = x < screen_width ? x : screen_width;
    clip_y0 = y < screen_height ? y : screen_height;
    clip_x1 = w < screen_width - clip_x0 ? clip_x0 + w : screen_width;
    clip_y1 = h < screen_height - clip_y0 ? clip_y0 + h : screen_height;
}
void clear_clip_rect(void) { clip_enabled = 0; }
int gui_clip_bounds(uint32_t *x0, uint32_t *y0, uint32_t *x1, uint32_t *y1) {
    if (*x1 > screen_width) *x1 = screen_width;
    if (*y1 > screen_height) *y1 = screen_height;
    if (clip_enabled) {
        if (*x0 < clip_x0) *x0 = clip_x0;
        if (*y0 < clip_y0) *y0 = clip_y0;
        if (*x1 > clip_x1) *x1 = clip_x1;
        if (*y1 > clip_y1) *y1 = clip_y1;
    }
    return *x0 < *x1 && *y0 < *y1;
}
int gui_point_visible(uint32_t x, uint32_t y) {
    return x < screen_width && y < screen_height &&
        (!clip_enabled || (x >= clip_x0 && x < clip_x1 && y >= clip_y0 && y < clip_y1));
}
uint8_t* gui_render_buffer(void) { return framebuffer; }
void gui_present_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    if (!render_buffer || framebuffer != render_buffer || !display_buffer ||
        x >= screen_width || y >= screen_height) return;
    if (w > screen_width - x) w = screen_width - x;
    if (h > screen_height - y) h = screen_height - y;
    uint32_t pitch = get_pitch(), bpp = get_bytes_per_pixel();
    uint8_t use_pageflip = (uint8_t)vbe_bga_pageflip_active();
    uint8_t* target = use_pageflip ? vbe_bga_back_buffer() : display_buffer;
    if (use_pageflip) vbe_bga_note_damage(x, y, w, h);
    vbe_note_present_copy(w * h);
    for (uint32_t row = y; row < y + h; row++) {
        uint32_t offset = row * pitch + x * bpp;
        pixel_copy_bytes(target + offset, render_buffer + offset, w * bpp);
    }
}

void set_pixel(uint32_t x, uint32_t y, uint32_t color) {
    if (gui_point_visible(x, y)) {
        uint32_t bytes_per_pixel = get_bytes_per_pixel();
        uint32_t packed = vbe_pack_color(color);
        uint8_t* pixel_ptr = framebuffer + (y * get_pitch()) + (x * bytes_per_pixel);
        
        if (bytes_per_pixel == 4) {
            *(uint32_t*)pixel_ptr = packed;
        } else {
            for (uint32_t i = 0; i < bytes_per_pixel; i++) {
                pixel_ptr[i] = (packed >> (i * 8)) & 0xFF;
            }
        }
    }
}

void draw_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color) {
    for (uint32_t i = 0; i < w; i++) {
        set_pixel(x + i, y, color);
        set_pixel(x + i, y + h - 1, color);
    }
    for (uint32_t j = 0; j < h; j++) {
        set_pixel(x, y + j, color);
        set_pixel(x + w - 1, y + j, color);
    }
}

void fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color) {
    uint32_t start_x = x;
    uint32_t start_y = y;
    uint32_t end_x = x + w;
    uint32_t end_y = y + h;

    if (end_x < start_x || end_y < start_y ||
        !gui_clip_bounds(&start_x, &start_y, &end_x, &end_y)) return;

    uint32_t bytes_per_pixel = get_bytes_per_pixel();
    uint32_t pitch = get_pitch();
    uint32_t packed = vbe_pack_color(color);

    for (uint32_t j = start_y; j < end_y; j++) {
        uint8_t* row = framebuffer + (j * pitch) + (start_x * bytes_per_pixel);
        if (bytes_per_pixel == 4) {
            uint32_t* row32 = (uint32_t*)row;
            for (uint32_t i = start_x; i < end_x; i++) {
                *row32++ = packed;
            }
        } else if (bytes_per_pixel == 3) {
            uint8_t c0 = packed & 0xFF;
            uint8_t c1 = (packed >> 8) & 0xFF;
            uint8_t c2 = (packed >> 16) & 0xFF;
            for (uint32_t i = start_x; i < end_x; i++) {
                row[0] = c0;
                row[1] = c1;
                row[2] = c2;
                row += 3;
            }
        } else {
            for (uint32_t i = start_x; i < end_x; i++) {
                for (uint32_t b = 0; b < bytes_per_pixel; b++) {
                    row[b] = (packed >> (b * 8)) & 0xFF;
                }
                row += bytes_per_pixel;
            }
        }
    }
}

void draw_char(uint32_t x, uint32_t y, char c, uint32_t color) {
    // Simple 8x8 font rendering
    uint8_t idx = (uint8_t)c;
    
    // Space character - skip rendering (blank)
    if (idx == ' ') {
        return;
    }
    
    // Safety check: if character is out of range or font data is all zeros, use a fallback
    int is_empty = 1;
    for (int i = 0; i < 8; i++) {
        if (font[idx][i] != 0) {
            is_empty = 0;
            break;
        }
    }
    
    // If font data is empty, draw a simple box as fallback
    if (is_empty) {
        draw_rect(x, y, 8, 8, color);
        return;
    }
    
    const uint8_t* char_data = font[idx];
    for (int j = 0; j < 8; j++) {
        for (int i = 0; i < 8; i++) {
            if (char_data[j] & (1 << (7 - i))) {
                set_pixel(x + i, y + j, color);
            }
        }
    }
}

// Blend the grayscale UI glyphs over the already composed background.
void draw_ui_string(uint32_t x, uint32_t y, const char* str, uint32_t color, uint32_t max_width) {
    if (!str) return;
    uint32_t cw=desktop_preferences.large_text ? 10 : 8;
    uint32_t chh=desktop_preferences.large_text ? 15 : 12;
    uint32_t used=0, bpp=get_bytes_per_pixel(), pitch=get_pitch();
    while (*str && max_width-used >= cw) {
        unsigned int ch=(unsigned char)*str++;
        if (ch<32 || ch>126) ch='?';
        for (uint32_t row=0;row<chh;row++) for (uint32_t col=0;col<cw;col++) {
            uint32_t a=ui_font[ch-32][row*12/chh][col*8/cw];
            uint32_t px=x+col, py=y+row;
            if (!a || !gui_point_visible(px,py)) continue;
            if (a==255) { set_pixel(px,py,color); continue; }
            uint32_t bg=vbe_unpack_pixel(framebuffer+py*pitch+px*bpp,bpp), inv=255-a;
            uint32_t r=(((color>>16)&255)*a+((bg>>16)&255)*inv+127)/255;
            uint32_t g=(((color>>8)&255)*a+((bg>>8)&255)*inv+127)/255;
            uint32_t b=((color&255)*a+(bg&255)*inv+127)/255;
            set_pixel(px,py,(r<<16)|(g<<8)|b);
        }
        x+=cw; used+=cw;
    }
}

void draw_string(uint32_t x, uint32_t y, const char* str, uint32_t color) {
    while (*str) {
        draw_char(x, y, *str++, color);
        x += 8;
    }
}

// Window management functions
window_t* create_window(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const char* title) {
    if (window_count >= MAX_WINDOWS) return NULL;
    if (!title) return NULL;

    // Reject dimensions that can't be drawn or would overflow the
    // framebuffer size computation (w*h*4). Callers include ring-3 apps.
    uint32_t scr_w = get_screen_width();
    uint32_t scr_h = get_screen_height();
    if (w < 40 || h < TITLE_BAR_HEIGHT + 10) return NULL;
    if (w > scr_w || h > scr_h) return NULL;
    if (x >= scr_w) x = 0;
    if (y >= scr_h) y = 0;

    // Find a free pool slot — slot addresses stay stable for the window's
    // lifetime, and generation bumps make stale handles detectable.
    window_t* win = 0;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (!win_storage[i].slot_used) { win = &win_storage[i]; break; }
    }
    if (!win) return NULL;
    memset(win, 0, sizeof(window_t));
    win->slot_used = 1;
    win->generation = ++next_window_gen;
    if (win->generation == 0) win->generation = ++next_window_gen;
    windows[window_count++] = win;
    win->x = x; win->y = y; win->width = w; win->height = h;
    // Copy title safely without relying on the C runtime
    int i;
    for (i = 0; i < 31 && title[i]; i++) {
        win->title[i] = title[i];
    }
    win->title[i] = '\0';
    win->visible = 1;
    win->focused = 1;
    win->minimized = 0;
    win->maximized = 0;
    win->dirty = 1;
    win->data = 0;
    win->data_pages = 0;
    win->type = WINDOW_TYPE_GENERIC;
    win->on_resize = 0;
    win->owner_pid = 0;
    win->ev_head = 0;
    win->ev_tail = 0;

    cli();
    for (int j = 0; j < window_count - 1; j++) {
        if (windows[j]->focused)
            gui_request_window_damage(windows[j]->x, windows[j]->y, windows[j]->width, windows[j]->height);
        windows[j]->focused = 0;
    }
    
    // Allocate window framebuffer
    uint32_t size_bytes = w * h * 4;
    uint32_t pages_needed = (size_bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    win->framebuffer = (uint32_t*)pmm_alloc_pages(pages_needed);
    if (win->framebuffer) {
        memset(win->framebuffer, 0, size_bytes);
        win->allocated_width = w - 2;   // Content dimensions
        win->allocated_height = h - TITLE_BAR_HEIGHT - 2;
        win->stride = w;                // Use full window width as stride
    }
    sti();

    // New windows must become visible immediately (incl. windows created by
    // ring-3 apps via SYS_GUI_WIN_CREATE).
    gui_request_window_damage(win->x, win->y, win->width, win->height);
    gui_request_taskbar_redraw();

    return win;
}

void bring_to_front(window_t* win) {
    if (!win || window_count <= 1) return;

    int index = -1;
    for (int i = 0; i < window_count; i++) {
        if (windows[i]->focused) gui_request_window_damage(windows[i]->x, windows[i]->y, windows[i]->width, windows[i]->height);
        windows[i]->focused = 0;
        if (windows[i] == win) {
            index = i;
        }
    }
    if (index < 0) return;

    window_t* moved = windows[index];
    for (int i = index; i < window_count - 1; i++) {
        windows[i] = windows[i + 1];
    }
    windows[window_count - 1] = moved;
    windows[window_count - 1]->focused = 1;
    gui_request_window_damage(win->x, win->y, win->width, win->height);
    gui_request_taskbar_redraw();
}

// Focus the topmost visible window other than `excluded` (may be NULL).
// Used when a focused window disappears or its owning process exits so
// keystrokes keep landing somewhere useful (typically the terminal).
void gui_refocus_topmost(window_t* excluded) {
    for (int i = 0; i < window_count; i++) {
        windows[i]->focused = 0;
    }
    for (int i = window_count - 1; i >= 0; i--) {
        if (windows[i] != excluded && windows[i]->visible) {
            windows[i]->focused = 1;
            gui_request_window_redraw(windows[i]);
            return;
        }
    }
}

void close_window(window_t* win) {
    if (!win) return;
    int was_focused = win->focused;
    win->visible = 0;
    win->focused = 0;
    if (was_focused) gui_refocus_topmost(win);
}

// Called when a process exits: if its surviving console window still holds
// keyboard focus, hand focus to the window beneath it so the user can keep
// typing in the terminal that launched it.
void gui_process_exited(void* win_ptr) {
    window_t* win = (window_t*)win_ptr;
    if (!win) return;
    int live = 0;
    for (int i = 0; i < window_count; i++) {
        if (windows[i] == win) { live = 1; break; }
    }
    if (!live || !win->focused) return;
    gui_refocus_topmost(win);
}

void* gui_alloc_window_data(window_t* win, uint32_t bytes) {
    if (!win || bytes == 0) return 0;
    uint32_t pages = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    void* p = pmm_alloc_pages(pages);
    if (!p) return 0;
    memset(p, 0, pages * PAGE_SIZE);
    if (win->data && win->data_pages) {
        pmm_free_pages(win->data, win->data_pages);
    }
    win->data = p;
    win->data_pages = pages;
    return p;
}

void destroy_window(window_t* win) {
    if (!win) return;

    // Detach any process console that points at this window — otherwise the
    // process's next stdout write would touch freed window state — and close
    // its stdin: read(0) returns EOF so interactive apps exit gracefully,
    // while processes that never read stdin keep running headless.
    {
        extern void process_console_closed(process_t* p);
        process_t* tbl = (process_t*)process_get_table();
        for (int i = 0; i < process_get_table_count(); i++) {
            if (tbl[i].console_win == win) {
                tbl[i].console_win = 0;
                process_console_closed(&tbl[i]);
            }
        }
    }

    gui_request_window_damage(win->x, win->y, win->width, win->height);
    gui_request_taskbar_redraw();
    // 1. Free window framebuffer + per-window state page(s)
    if (win->framebuffer) {
        uint32_t size_bytes = win->width * win->height * 4;
        uint32_t pages = (size_bytes + PAGE_SIZE - 1) / PAGE_SIZE;
        pmm_free_pages(win->framebuffer, pages);
        win->framebuffer = NULL;
    }
    if (win->data && win->data_pages) {
        pmm_free_pages(win->data, win->data_pages);
        win->data = NULL;
        win->data_pages = 0;
    }

    // 2. Find it in the array and shift (pointers only — the struct itself
    //    never moves, so outstanding handles stay meaningful until reuse)
    int index = -1;
    for (int i = 0; i < window_count; i++) {
        if (windows[i] == win) {
            index = i;
            break;
        }
    }

    if (index >= 0) {
        int was_focused = win->focused;
        cli();
        win->slot_used = 0;   // stale handles now fail gui_validate_window
        for (int i = index; i < window_count - 1; i++) {
            windows[i] = windows[i + 1];
        }
        window_count--;
        sti();
        // The exposed area was invalidated before freeing the window.
        // If the destroyed window held keyboard focus, hand it to the
        // topmost surviving window (e.g. the terminal behind an app's
        // console) so typing keeps working without a click.
        if (was_focused) gui_refocus_topmost(NULL);
    }
}

void gui_push_event(window_t* win, uint32_t type, uint32_t d0, uint32_t d1, uint32_t d2) {
    if (!win) return;
    uint16_t next = (win->ev_head + 1) % WIN_EVENT_QUEUE_SIZE;
    if (next == win->ev_tail) {
        // Full: drop the oldest event
        win->ev_tail = (win->ev_tail + 1) % WIN_EVENT_QUEUE_SIZE;
    }
    app_event_t* ev = &win->ev_queue[win->ev_head];
    ev->type = type; ev->d0 = d0; ev->d1 = d1; ev->d2 = d2;
    win->ev_head = next;
}

int gui_pop_event(window_t* win, app_event_t* out) {
    if (!win || !out) return 0;
    if (win->ev_head == win->ev_tail) return 0;
    *out = win->ev_queue[win->ev_tail];
    win->ev_tail = (win->ev_tail + 1) % WIN_EVENT_QUEUE_SIZE;
    return 1;
}

// Push a mouse-move event, overwriting an unconsumed tail MOVE so a fast
// drag can't flood the 16-deep queue with stale positions.
void gui_push_move_event(window_t* win, uint32_t x, uint32_t y, uint32_t buttons) {
    if (!win) return;
    if (win->ev_head != win->ev_tail) {
        uint16_t prev = (win->ev_head + WIN_EVENT_QUEUE_SIZE - 1) % WIN_EVENT_QUEUE_SIZE;
        if (win->ev_queue[prev].type == APP_EVT_MOUSE_MOVE) {
            win->ev_queue[prev].d0 = x;
            win->ev_queue[prev].d1 = y;
            win->ev_queue[prev].d2 = buttons;
            return;
        }
    }
    gui_push_event(win, APP_EVT_MOUSE_MOVE, x, y, buttons);
}

// Opaque handle given to ring-3 apps: (slot_index << 16) | generation.
// Reordering can't break it (structs never move) and reuse is caught by the
// generation counter bumped on every create.
uint32_t gui_window_handle(window_t* win) {
    if (!win) return 0;
    uint32_t idx = (uint32_t)(win - win_storage);
    return (idx << 16) | (uint32_t)(win->generation & 0xFFFF);
}

// Resolve a handle back to a window (also accepts a live window_t* from
// kernel callers for backwards compatibility).
window_t* gui_validate_window(void* ptr) {
    if (!ptr) return 0;
    uint32_t handle = (uint32_t)ptr;
    uint32_t idx = handle >> 16;
    if (idx < MAX_WINDOWS) {
        window_t* w = &win_storage[idx];
        if (w->slot_used && w->generation == (uint16_t)(handle & 0xFFFF)) {
            // Must actually be present in the window list
            for (int i = 0; i < window_count; i++) {
                if (windows[i] == w) return w;
            }
            return 0;
        }
    }
    // Kernel path: raw pointer into the pool, still live.
    if ((window_t*)ptr >= win_storage && (window_t*)ptr < win_storage + MAX_WINDOWS &&
        ((window_t*)ptr)->slot_used) {
        for (int i = 0; i < window_count; i++) {
            if (windows[i] == (window_t*)ptr) return (window_t*)ptr;
        }
    }
    return 0;
}

void gui_close_process_windows(uint32_t pid) {
    if (!pid) return;
    // destroy_window shifts the array down, so restart the scan each time.
    for (;;) {
        int found = 0;
        for (int i = 0; i < window_count; i++) {
            if (windows[i]->owner_pid == pid) {
                destroy_window(windows[i]);
                found = 1;
                break;
            }
        }
        if (!found) break;
    }
}

void reallocate_window_buffer(window_t* win, uint32_t new_w, uint32_t new_h) {
    if (!win) return;
    if (new_w < 40 || new_h < TITLE_BAR_HEIGHT + 10) return;
    if (new_w > get_screen_width() || new_h > get_screen_height()) return;

    cli();
    // 1. Free old buffer
    if (win->framebuffer) {
        uint32_t old_content_w = win->allocated_width;
        uint32_t old_content_h = win->allocated_height;
        uint32_t old_size = (old_content_w + 2) * (old_content_h + TITLE_BAR_HEIGHT + 2) * 4;
        uint32_t old_pages = (old_size + PAGE_SIZE - 1) / PAGE_SIZE;
        pmm_free_pages(win->framebuffer, old_pages);
    }

    // 2. Allocate new buffer
    uint32_t new_size = new_w * new_h * 4;
    uint32_t new_pages = (new_size + PAGE_SIZE - 1) / PAGE_SIZE;
    win->framebuffer = (uint32_t*)pmm_alloc_pages(new_pages);
    if (win->framebuffer) {
        memset(win->framebuffer, 0, new_size);
        win->allocated_width = new_w - 2;
        win->allocated_height = new_h - TITLE_BAR_HEIGHT - 2;
        win->stride = new_w;
    }
    win->dirty = 1;
    sti();

    // Tell an app-owned window its content size changed
    if (win->owner_pid) {
        gui_push_event(win, APP_EVT_RESIZE, win->allocated_width, win->allocated_height, 0);
    }
}

// Update each window's backing store once per change, independently of visibility.
void gui_prepare_window(window_t* win) {
    if (!win || !win->visible || !win->dirty) return;
    win->dirty = 0;
    // Rebuild widget UIs into the window framebuffer BEFORE blitting so a
    // single light redraw (no wallpaper) shows the latest content.
    if (win->type == WINDOW_TYPE_CALCULATOR && win->data) {
        win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_WHITE);
        draw_calculator_ui(win);
    } else if (win->type == WINDOW_TYPE_SOUND_TEST && win->data) {
        win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_WHITE);
        draw_sound_test_ui(win);
    } else if (win->type == WINDOW_TYPE_SNAKE && win->data) {
        win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_BLACK);
        draw_snake_ui(win);
    } else if (win->type == WINDOW_TYPE_PONG && win->data) {
        win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_BLACK);
        draw_pong_ui(win);
    } else if (win->type == WINDOW_TYPE_GEOMETRY_DASH && win->data) {
        win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_BLACK);
        draw_geometry_dash_ui(win);
    } else if (win->type == WINDOW_TYPE_INSTALLER && win->data) {
        win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_WHITE);
        draw_installer_ui(win);
    } else if (win->type == WINDOW_TYPE_TASK_MANAGER && win->data) {
        win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_WHITE);
        draw_task_manager_ui(win);
    } else if (win->type == WINDOW_TYPE_SETTINGS && win->data) {
        win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_WHITE);
        draw_control_panel_ui(win);
    } else if (win->type == WINDOW_TYPE_LOG_VIEWER && win->data) {
        win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_BLACK);
        draw_log_viewer_ui(win);
    } else if (win->type == WINDOW_TYPE_FILE_DIALOG && win->data) {
        win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_WHITE);
        draw_file_dialog_ui(win);
    } else if (win->type == WINDOW_TYPE_CONFIRM_DIALOG && win->data) {
        win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_WHITE);
        draw_confirm_dialog_ui(win);
    } else if (win->type == WINDOW_TYPE_PROPERTIES_DIALOG && win->data) {
        win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_WHITE);
        draw_properties_dialog_ui(win);
    } else if (win->type == WINDOW_TYPE_APP_STORE && win->data) {
        store_draw(win);
    } else if (win->type == WINDOW_TYPE_BROWSER && win->data) {
        browser_draw(win);
    }

}

void draw_window(window_t* win) {
    if (!win || !win->visible) return;

    // SAFETY: Prevent underflow if window is too small
    if (win->width < 40 || win->height < TITLE_BAR_HEIGHT + 10) return;

    gui_prepare_window(win);

    // Draw window border
    draw_rect(win->x, win->y, win->width, win->height, COLOR_DARK_GRAY);
    
    // Draw title bar
    fill_rect(win->x + 1, win->y + 1, win->width - 2, TITLE_BAR_HEIGHT, 
              win->focused ? desktop_accent() : (desktop_preferences.high_contrast ? 0x000000 : COLOR_GRAY));
    
    // Draw title
    draw_ui_string(win->x + 5, win->y + 4, win->title, (win->focused && desktop_preferences.high_contrast) ? COLOR_BLACK : COLOR_WHITE,
                   win->width > 70 ? win->width - 70 : 0);

    // Draw buttons (Right to Left: X, [], _)
    uint32_t btn_x = win->x + win->width - CLOSE_BUTTON_SIZE - CLOSE_BUTTON_MARGIN - 1;
    uint32_t btn_y = win->y + CLOSE_BUTTON_MARGIN + 1;
    
    // X (Close)
    fill_rect(btn_x, btn_y, CLOSE_BUTTON_SIZE, CLOSE_BUTTON_SIZE,
              desktop_hover_matches(btn_x, btn_y) ? 0xFF5555 : COLOR_RED);
    draw_string(btn_x + 4, btn_y + 4, "X", COLOR_WHITE);
    
    // [] (Maximize)
    btn_x -= MAXIMIZE_BUTTON_OFFSET;
    fill_rect(btn_x, btn_y, CLOSE_BUTTON_SIZE, CLOSE_BUTTON_SIZE,
              desktop_hover_matches(btn_x, btn_y) ? 0x596574 : COLOR_DARK_GRAY);
    draw_string(btn_x + 3, btn_y + 4, "[]", COLOR_WHITE);

    // _ (Minimize)
    btn_x -= (MINIMIZE_BUTTON_OFFSET - MAXIMIZE_BUTTON_OFFSET);
    fill_rect(btn_x, btn_y, CLOSE_BUTTON_SIZE, CLOSE_BUTTON_SIZE,
              desktop_hover_matches(btn_x, btn_y) ? 0x596574 : COLOR_DARK_GRAY);
    draw_string(btn_x + 4, btn_y + 4, "_", COLOR_WHITE);
    
    // Draw window content (Optimized row-by-row copy with CLIPPING)
    if (win->framebuffer) {
        // SAFETY: Handle underflow if width/height < 2
        if (win->width < 2 || win->height < TITLE_BAR_HEIGHT + 2) return;
        
        uint32_t content_w = win->width - 2;
        uint32_t content_h = win->height - TITLE_BAR_HEIGHT - 2;
        uint32_t bytes_per_pixel = get_bytes_per_pixel();
        uint32_t screen_pitch = get_pitch();
        
        // Final sanity check for buffer dimensions
        if (content_w > win->allocated_width) content_w = win->allocated_width;
        if (content_h > win->allocated_height) content_h = win->allocated_height;

        uint32_t left = win->x + 1, top = win->y + TITLE_BAR_HEIGHT + 1;
        uint32_t right = left + content_w, bottom = top + content_h;
        if (!gui_clip_bounds(&left, &top, &right, &bottom)) {
            return;
        }
        for (uint32_t target_y = top; target_y < bottom; target_y++) {
            uint32_t j = target_y - (win->y + TITLE_BAR_HEIGHT + 1);
            if (target_y >= screen_height) break; // Vertically off-screen
            
            // Horizontal clipping
            uint32_t win_start_x = left;
            if (win_start_x >= screen_width) break; // Entirely to the right
            
            uint32_t copy_width = right - left;
            if (win_start_x + copy_width > screen_width) {
                copy_width = screen_width - win_start_x;
            }

            uint8_t* target_row = framebuffer + (target_y * screen_pitch) + (win_start_x * bytes_per_pixel);
            uint32_t* src_row = &win->framebuffer[j * win->stride + left - (win->x + 1)];

            if (bytes_per_pixel == 4) {
                pixel_copy_bytes(target_row, src_row, copy_width * 4);
            } else if (bytes_per_pixel == 3) {
                pixel_copy_32_to_24(target_row, src_row, copy_width);
            } else {
                for (uint32_t i = 0; i < copy_width; i++) {
                    uint32_t pix = src_row[i];
                    for (uint32_t b = 0; b < bytes_per_pixel; b++)
                        target_row[b] = (pix >> (b * 8)) & 0xFF;
                    target_row += bytes_per_pixel;
                }
            }
        }
    }


}

// Mark a window's content as changed and request a repaint.
static void gui_mark_window_changed(window_t* win) {
    if (gui_redraw_in_progress) return;
    if (win) win->dirty = 1;
    gui_redraw_requested = 1;
}

void win_set_pixel(window_t* win, uint32_t x, uint32_t y, uint32_t color) {
    if (!win || !win->framebuffer) return;
    if (x < win->allocated_width && y < win->allocated_height) {
        uint32_t packed = vbe_pack_color(color);
        win->framebuffer[y * win->stride + x] = packed;
        gui_mark_window_changed(win);
    }
}

void win_fill_rect(window_t* win, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color) {
    if (!win || !win->framebuffer) return;
    // SAFETY: Prevent underflow or massive loops
    if (w > 2000 || h > 2000) return; 
    
    uint32_t packed = vbe_pack_color(color);
    for (uint32_t j = 0; j < h; j++) {
        uint32_t py = y + j;
        if (py >= win->allocated_height) break;
        for (uint32_t i = 0; i < w; i++) {
            uint32_t px = x + i;
            if (px < win->allocated_width) {
                win->framebuffer[py * win->stride + px] = packed;
            }
        }
    }
    gui_mark_window_changed(win);
}

// Bulk copy of ARGB pixels into the window framebuffer (clipped). src is a
// kernel-visible buffer of w*h 32-bit colors, packed with vbe_pack_color.
void win_blit_pixels(window_t* win, int32_t x, int32_t y, uint32_t w, uint32_t h,
                     const uint32_t* src) {
    if (!win || !win->framebuffer || !src) return;
    int64_t dst_x = x, dst_y = y;
    uint64_t src_x = 0, src_y = 0, copy_w = w, copy_h = h;
    if (dst_x < 0) {
        uint64_t clipped = (uint64_t)-dst_x;
        if (clipped >= copy_w) goto done;
        src_x = clipped;
        copy_w -= clipped;
        dst_x = 0;
    }
    if (dst_y < 0) {
        uint64_t clipped = (uint64_t)-dst_y;
        if (clipped >= copy_h) goto done;
        src_y = clipped;
        copy_h -= clipped;
        dst_y = 0;
    }
    if (dst_x >= win->allocated_width || dst_y >= win->allocated_height) goto done;
    if (copy_w > win->allocated_width - (uint32_t)dst_x)
        copy_w = win->allocated_width - (uint32_t)dst_x;
    if (copy_h > win->allocated_height - (uint32_t)dst_y)
        copy_h = win->allocated_height - (uint32_t)dst_y;

    if (copy_w && copy_h && vbe_is_bgr888()) {
        for (uint64_t row = 0; row < copy_h; row++) {
            const uint32_t* source = src + (size_t)(src_y + row) * w + (size_t)src_x;
            uint32_t* target = win->framebuffer +
                (size_t)(dst_y + row) * win->stride + (size_t)dst_x;
            int copy_compatible = 1;
            for (uint64_t col = 0; col < copy_w; col++) {
                if (source[col] & 0xFF000000u) {
                    copy_compatible = 0;
                    break;
                }
            }
            if (copy_compatible) {
                pixel_copy_bytes(target, source, (size_t)copy_w * sizeof(uint32_t));
            } else {
                for (uint64_t col = 0; col < copy_w; col++)
                    target[col] = vbe_pack_color(source[col]);
            }
        }
    } else if (copy_w && copy_h) {
        for (uint64_t row = 0; row < copy_h; row++) {
            const uint32_t* source = src + (size_t)(src_y + row) * w + (size_t)src_x;
            uint32_t* target = win->framebuffer +
                (size_t)(dst_y + row) * win->stride + (size_t)dst_x;
            for (uint64_t col = 0; col < copy_w; col++)
                target[col] = vbe_pack_color(source[col]);
        }
    }
done:
    gui_mark_window_changed(win);
}

// Bulk read of a window framebuffer rect into dst (ARGB u32 per pixel,
// inverse of win_blit_pixels). Out-of-range pixels are left as 0xFF000000.
void win_read_pixels(window_t* win, int32_t x, int32_t y, uint32_t w, uint32_t h,
                     uint32_t* dst) {
    if (!win || !win->framebuffer || !dst) return;
    int direct = vbe_is_bgr888();
    for (uint32_t j = 0; j < h; j++) {
        int64_t py = (int64_t)y + j;
        uint32_t* output = dst + (size_t)j * w;
        for (uint32_t i = 0; i < w; i++) output[i] = 0xFF000000u;
        if (py < 0 || py >= win->allocated_height) continue;

        int64_t px = x;
        uint64_t dst_x = 0, copy_w = w;
        if (px < 0) {
            uint64_t clipped = (uint64_t)-px;
            if (clipped >= copy_w) continue;
            dst_x = clipped;
            copy_w -= clipped;
            px = 0;
        }
        if (px >= win->allocated_width) continue;
        if (copy_w > win->allocated_width - (uint32_t)px)
            copy_w = win->allocated_width - (uint32_t)px;
        if (!copy_w) continue;

        const uint32_t* source = win->framebuffer +
            (size_t)py * win->stride + (size_t)px;
        uint32_t* target = output + (size_t)dst_x;
        if (direct) {
            pixel_copy_bytes(target, source, (size_t)copy_w * sizeof(uint32_t));
            for (uint64_t col = 0; col < copy_w; col++)
                target[col] &= 0x00FFFFFFu;
        } else {
            for (uint64_t col = 0; col < copy_w; col++)
                target[col] = vbe_unpack_pixel(
                    (const uint8_t*)&source[col], sizeof(uint32_t));
        }
    }
}

void win_draw_rect(window_t* win, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color) {
    for (uint32_t i = 0; i < w; i++) {
        win_set_pixel(win, x + i, y, color);
        win_set_pixel(win, x + i, y + h - 1, color);
    }
    for (uint32_t j = 0; j < h; j++) {
        win_set_pixel(win, x, y + j, color);
        win_set_pixel(win, x + w - 1, y + j, color);
    }
}

void win_draw_string(window_t* win, uint32_t x, uint32_t y, const char* str, uint32_t color) {
    if (!win || !str) return;
    while (*str) {
        char c = *str++;
        uint8_t idx = (uint8_t)c;
        
        // Space character - skip rendering (blank)
        if (idx == ' ') {
            x += 8;
            if (x >= win->allocated_width) break;
            continue;
        }
        
        // Safety check: if font data is empty, draw a simple box as fallback
        int is_empty = 1;
        for (int i = 0; i < 8; i++) {
            if (font[idx][i] != 0) {
                is_empty = 0;
                break;
            }
        }
        
        if (is_empty) {
            win_draw_rect(win, x, y, 8, 8, color);
        } else {
            const uint8_t* char_data = font[idx];
            for (int j = 0; j < 8; j++) {
                if (y + j >= win->allocated_height) break;
                for (int i = 0; i < 8; i++) {
                    if (x + i >= win->allocated_width) break;
                    if (char_data[j] & (1 << (7 - i))) {
                        win_set_pixel(win, x + i, y + j, color);
                    }
                }
            }
        }
        x += 8;
        if (x >= win->allocated_width) break;
    }
    gui_mark_window_changed(win);
}

static fs_node_t* get_default_wallpaper_file(void) {
    fs_node_t* root = fs_get_root();
    if (!root) return 0;

    fs_node_t* pics = fs_find_child(root, "PICTURES");
    if (!pics) return 0;

    return fs_find_child(pics, "WALLPAPER.BMP");
}

static int blit_bmp_region_to_framebuffer(uint8_t* d, uint32_t rx, uint32_t ry, uint32_t rw, uint32_t rh) {
    if (!d || d[0] != 'B' || d[1] != 'M' || rw == 0 || rh == 0) return 0;

    uint32_t bfOff = (uint32_t)d[10] | ((uint32_t)d[11] << 8) | ((uint32_t)d[12] << 16) | ((uint32_t)d[13] << 24);
    int32_t w = (int32_t)d[18] | ((int32_t)d[19] << 8) | ((int32_t)d[20] << 16) | ((int32_t)d[21] << 24);
    int32_t h = (int32_t)d[22] | ((int32_t)d[23] << 8) | ((int32_t)d[24] << 16) | ((int32_t)d[25] << 24);
    uint16_t bpp = (uint16_t)d[28] | ((uint16_t)d[29] << 8);

    if (w <= 0 || h == 0) return 0;
    if (bpp != 24 && bpp != 32) return 0;

    uint32_t screen_w = get_screen_width();
    uint32_t screen_h = get_screen_height();
    if (screen_w == 0 || screen_h == 0) return 0;

    uint32_t src_bpp = (uint32_t)(bpp / 8);
    uint32_t abs_h = (h < 0) ? (uint32_t)(-h) : (uint32_t)h;
    uint32_t row_bytes = (((uint32_t)bpp * (uint32_t)w) + 31u) / 32u * 4u;
    uint8_t* src_base = d + bfOff;
    uint32_t bytes_per_pixel = get_bytes_per_pixel();
    uint32_t pitch = get_pitch();
    if (!framebuffer || bytes_per_pixel == 0) return 0;

    uint32_t x0 = rx;
    uint32_t y0 = ry;
    uint32_t x1 = rx + rw;
    uint32_t y1 = ry + rh;
    if (x0 >= screen_w || y0 >= screen_h) return 0;
    if (x1 > screen_w) x1 = screen_w;
    if (y1 > screen_h) y1 = screen_h;
    if (!gui_clip_bounds(&x0, &y0, &x1, &y1)) return 0;

    if ((uint32_t)w == screen_w && abs_h == screen_h) {
        for (uint32_t dy = y0; dy < y1; dy++) {
            uint32_t src_y = (h > 0) ? (screen_h - 1 - dy) : dy;
            uint8_t* src_row = src_base + (src_y * row_bytes);
            uint8_t* dst_row = framebuffer + (dy * pitch);

            for (uint32_t dx = x0; dx < x1; dx++) {
                uint8_t* src_px = src_row + (dx * src_bpp);
                uint32_t color = ((uint32_t)src_px[2] << 16) | ((uint32_t)src_px[1] << 8) | (uint32_t)src_px[0];
                uint32_t packed = vbe_pack_color(color);
                uint8_t* dst_px = dst_row + (dx * bytes_per_pixel);

                if (bytes_per_pixel == 4) {
                    *(uint32_t*)dst_px = packed;
                } else {
                    for (uint32_t i = 0; i < bytes_per_pixel; i++) {
                        dst_px[i] = (packed >> (i * 8)) & 0xFF;
                    }
                }
            }
        }
        return 1;
    }

    for (uint32_t dy = y0; dy < y1; dy++) {
        uint32_t sy = (dy * abs_h) / screen_h;
        if (sy >= abs_h) sy = abs_h - 1;
        if (h > 0) sy = abs_h - 1 - sy;

        uint8_t* src_row = src_base + (sy * row_bytes);
        uint8_t* dst_row = framebuffer + (dy * pitch);

        for (uint32_t dx = x0; dx < x1; dx++) {
            uint32_t sx = (dx * (uint32_t)w) / screen_w;
            if (sx >= (uint32_t)w) sx = (uint32_t)w - 1;

            uint8_t* src_px = src_row + (sx * src_bpp);
            uint32_t color = ((uint32_t)src_px[2] << 16) | ((uint32_t)src_px[1] << 8) | (uint32_t)src_px[0];
            uint32_t packed = vbe_pack_color(color);
            uint8_t* dst_px = dst_row + (dx * bytes_per_pixel);

            if (bytes_per_pixel == 4) {
                *(uint32_t*)dst_px = packed;
            } else {
                for (uint32_t i = 0; i < bytes_per_pixel; i++) {
                    dst_px[i] = (packed >> (i * 8)) & 0xFF;
                }
            }
        }
    }

    return 1;
}

// Cache the decoded wallpaper in native pixel format. Allocation failure
// leaves the original decoder available as a fallback.
static uint8_t *wallpaper_cache;
static uint32_t wallpaper_pages, wallpaper_pitch, wallpaper_height;
static fs_node_t *wallpaper_file;
static const void *wallpaper_data;
static uint8_t wallpaper_valid;

void gui_wallpaper_file_changed(const void *file) {
    if (file == wallpaper_file) wallpaper_valid = 0;
}
static int draw_cached_wallpaper(fs_node_t *file, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    if (!file || !file->data || file->allocated_size < 54) return 0;
    uint32_t pitch = get_pitch(), sh = get_screen_height();
    if (!pitch || !sh || sh > 0xFFFFFFFFu / pitch) return 0;
    if (wallpaper_file != file || wallpaper_data != file->data ||
        wallpaper_pitch != pitch || wallpaper_height != sh) wallpaper_valid = 0;
    wallpaper_file = file; wallpaper_data = file->data;
    uint32_t bytes = pitch * sh, pages = bytes / PAGE_SIZE + (bytes % PAGE_SIZE != 0);
    if (wallpaper_cache && wallpaper_pages < pages) {
        pmm_free_pages(wallpaper_cache, wallpaper_pages);
        wallpaper_cache = 0; wallpaper_pages = 0; wallpaper_valid = 0;
    }
    if (!wallpaper_cache) {
        wallpaper_cache = pmm_alloc_pages(pages);
        if (wallpaper_cache) wallpaper_pages = pages;
    }
    wallpaper_pitch = pitch; wallpaper_height = sh;
    if (!wallpaper_cache) return blit_bmp_region_to_framebuffer(file->data, x, y, w, h);
    if (!wallpaper_valid) {
        uint8_t *saved_fb = framebuffer, saved_clip = clip_enabled;
        framebuffer = wallpaper_cache;
        clip_enabled = 0;
        wallpaper_valid = blit_bmp_region_to_framebuffer(file->data, 0, 0, get_screen_width(), sh);
        framebuffer = saved_fb; clip_enabled = saved_clip;
        if (!wallpaper_valid) return 0;
    }
    uint32_t right = x + w, bottom = y + h;
    if (right < x || bottom < y || !gui_clip_bounds(&x, &y, &right, &bottom)) return 1;
    uint32_t bpp = get_bytes_per_pixel();
    for (uint32_t row = y; row < bottom; row++) {
        uint32_t offset = row * pitch + x * bpp;
        pixel_copy_bytes(framebuffer + offset, wallpaper_cache + offset, (right - x) * bpp);
    }
    return 1;
}
static int draw_bmp_wallpaper(fs_node_t* file) {
    return draw_cached_wallpaper(file, 0, 0, get_screen_width(), get_screen_height());
}
void draw_wallpaper_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    if (!w || !h) return;
    if (desktop_preferences.wallpaper) {
        uint32_t sh=get_screen_height(), end=y+h;
        if (end<y || end>sh) end=sh;
        for (uint32_t row=y;row<end;row++) {
            uint32_t color=desktop_preferences.wallpaper==1 ?
                (row<sh/2 ? 0x27344F : 0x533B59) : (row<sh/2 ? 0x204B43 : 0x426B47);
            fill_rect(x,row,w,1,color);
        }
        return;
    }
    if (draw_cached_wallpaper(get_default_wallpaper_file(), x, y, w, h)) return;
    uint32_t sh = get_screen_height(), bottom = y + h;
    if (bottom < y || bottom > sh) bottom = sh;
    for (uint32_t dy = y; dy < bottom; dy++) {
        uint32_t color = dy < sh / 2 ? 0xFCFBF8 : 0xF7F5EF;
        if (dy >= sh - 120) color = 0xEEE7DA;
        fill_rect(x, dy, w, 1, color);
    }
}
static void draw_fallback_wallpaper(void) {
    uint32_t screen_w = get_screen_width();
    uint32_t screen_h = get_screen_height();

    fill_rect(0, 0, screen_w, screen_h, 0xF7F5EF);
    fill_rect(0, 0, screen_w, screen_h / 2, 0xFCFBF8);
    fill_rect(0, screen_h - 120, screen_w, 120, 0xEEE7DA);
    fill_rect(0, screen_h / 3, screen_w, 3, 0xE4DDD2);
    fill_rect(0, screen_h * 2 / 3, screen_w, 2, 0xE7E0D6);
}

void draw_desktop() {
    if (desktop_preferences.wallpaper) { draw_wallpaper_rect(0,0,get_screen_width(),get_screen_height()); return; }
    fs_node_t* wallpaper = get_default_wallpaper_file();
    if (!draw_bmp_wallpaper(wallpaper)) {
        draw_fallback_wallpaper();
    }
}

void draw_windows() {
    // Draw all windows in order
    for (int i = 0; i < window_count; i++) {
        if (windows[i]->visible) {
            draw_window(windows[i]);
        }
    }
}

// draw_taskbar is implemented in desktop.c to keep UI layout logic centralized.
// It is still declared in gui.h so it can be called from draw_desktop().

static void save_cursor_background(uint32_t base_x, uint32_t base_y) {
    uint32_t bytes_per_pixel = get_bytes_per_pixel();
    uint32_t pitch = get_pitch();

    for (uint32_t y = 0; y < CURSOR_H; y++) {
        for (uint32_t x = 0; x < CURSOR_W; x++) {
            uint32_t px = base_x + x;
            uint32_t py = base_y + y;
            uint8_t* dst = mouse_underlay + ((y * CURSOR_W) + x) * 4;

            if (px >= screen_width || py >= screen_height) {
                for (uint32_t i = 0; i < 4; i++) {
                    dst[i] = 0;
                }
                continue;
            }

            uint8_t* pixel = framebuffer + (py * pitch) + (px * bytes_per_pixel);
            for (uint32_t i = 0; i < bytes_per_pixel; i++) {
                dst[i] = pixel[i];
            }
            for (uint32_t i = bytes_per_pixel; i < 4; i++) {
                dst[i] = 0;
            }
        }
    }

    background_saved_x = base_x;
    background_saved_y = base_y;
    mouse_cursor_background_valid = 1;
}

static void restore_cursor_background_at(uint32_t base_x, uint32_t base_y);

static void restore_cursor_background(void) {
    // Restore to the exact position where background was saved
    restore_cursor_background_at(background_saved_x, background_saved_y);
}

static void restore_cursor_background_at(uint32_t base_x, uint32_t base_y) {
    if (!mouse_cursor_background_valid) {
        return;
    }

    uint32_t bytes_per_pixel = get_bytes_per_pixel();
    uint32_t pitch = get_pitch();

    // Restore the underlay to the EXACT position where it was saved
    // The underlay always contains the background from the last save_cursor_background call
    for (uint32_t y = 0; y < CURSOR_H; y++) {
        for (uint32_t x = 0; x < CURSOR_W; x++) {
            uint32_t px = base_x + x;
            uint32_t py = base_y + y;

            if (px >= screen_width || py >= screen_height) {
                continue;
            }

            uint8_t* pixel = framebuffer + (py * pitch) + (px * bytes_per_pixel);
            uint8_t* src = mouse_underlay + ((y * CURSOR_W) + x) * 4;
            for (uint32_t i = 0; i < bytes_per_pixel; i++) {
                pixel[i] = src[i];
            }
        }
    }
    mouse_cursor_background_valid = 0;
}

static void paint_cursor(uint32_t base_x, uint32_t base_y) {
    for (uint32_t y = 0; y < CURSOR_H; y++) {
        for (uint32_t x = 0; x < CURSOR_W; x++) {
            uint32_t px = base_x + x;
            uint32_t py = base_y + y;
            if (px >= screen_width || py >= screen_height) {
                continue;
            }

            // Full black outline + deep-gray fill: readable over both the
            // light and black parts of the desktop wallpaper.
            if (mouse_cursor_outline[y] & CURSOR_BIT(x)) {
                set_pixel(px, py, COLOR_BLACK);
            } else if (mouse_cursor_fill[y] & CURSOR_BIT(x)) {
                set_pixel(px, py, 0x404040);
            }
        }
    }
}

void draw_mouse() {
    // Don't draw cursor directly - only draw during desktop redraw
    // This prevents trails caused by cursor being drawn outside redraw cycle
    __asm__ volatile("cli");
    extern volatile uint8_t gui_redraw_requested;
    gui_redraw_requested = 1;
    __asm__ volatile("sti");
}

void hide_mouse_cursor() {
    __asm__ volatile("cli");
    if (mouse_cursor_visible) {
        restore_cursor_background();
    }
    mouse_cursor_visible = 0;
    mouse_cursor_background_valid = 0;
    __asm__ volatile("sti");
}

void move_mouse_cursor(uint32_t old_x, uint32_t old_y, uint32_t new_x, uint32_t new_y) {
    __asm__ volatile("cli");
    
    // If cursor hasn't moved, do nothing
    if (mouse_cursor_visible && saved_cursor_x == new_x && saved_cursor_y == new_y) {
        __asm__ volatile("sti");
        return;
    }
    
    // Restore background at old cursor position if cursor was visible
    if (mouse_cursor_visible) {
        restore_cursor_background();
    }
    
    // Save background at new cursor position
    save_cursor_background(new_x, new_y);
    
    // Draw cursor at new position
    paint_cursor(new_x, new_y);
    
    // Update saved cursor position
    saved_cursor_x = new_x;
    saved_cursor_y = new_y;
    mouse_cursor_visible = 1;
    
    __asm__ volatile("sti");
}

void refresh_mouse_cursor() {
    // Draw cursor directly at the end of desktop redraw cycle
    // This is safe because we're called after the desktop is fully redrawn
    __asm__ volatile("cli");
    if (gui_redraw_in_progress) {
        mouse_refresh_pending = 1;
        __asm__ volatile("sti");
        return;
    }
    
    // Reset the draw flag to ensure cursor can be redrawn after clicks
    mouse_cursor_drawn_this_cycle = 0;
    
    save_cursor_background((uint32_t)mouse_x, (uint32_t)mouse_y);
    saved_cursor_x = (uint32_t)mouse_x;
    saved_cursor_y = (uint32_t)mouse_y;
    paint_cursor(saved_cursor_x, saved_cursor_y);
    mouse_cursor_visible = 1;
    mouse_cursor_drawn_this_cycle = 1;
    __asm__ volatile("sti");
}

// Darken only the clipped rectangle, preserving the native pixel layout.
void gui_blend_black_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t alpha) {
    if (!alpha || !w || !h || x >= screen_width || y >= screen_height) return;
    if (alpha > 255) alpha = 255;
    uint32_t right = w > screen_width - x ? screen_width : x + w;
    uint32_t bottom = h > screen_height - y ? screen_height : y + h;
    if (!gui_clip_bounds(&x, &y, &right, &bottom)) return;
    uint32_t bpp = get_bytes_per_pixel(), pitch = get_pitch(), keep = 255 - alpha;
    int fast = vbe_is_bgr888();
    for (uint32_t row = y; row < bottom; row++) {
        uint8_t *p = framebuffer + row * pitch + x * bpp;
        for (uint32_t col = x; col < right; col++, p += bpp) {
            if (fast) {
                p[0] = (uint8_t)((p[0] * keep + 127) / 255);
                p[1] = (uint8_t)((p[1] * keep + 127) / 255);
                p[2] = (uint8_t)((p[2] * keep + 127) / 255);
            } else {
                uint32_t c = vbe_unpack_pixel(p, bpp);
                uint32_t r = (((c >> 16) & 255) * keep + 127) / 255;
                uint32_t g = (((c >> 8) & 255) * keep + 127) / 255;
                uint32_t b = ((c & 255) * keep + 127) / 255;
                uint32_t v = vbe_pack_color((r << 16) | (g << 8) | b);
                for (uint32_t k = 0; k < bpp; k++) p[k] = (uint8_t)(v >> (k * 8));
            }
        }
    }
}

// Render a temporary scaled window surface during a transition.
void gui_draw_window_preview(const uint32_t *src, uint32_t sw, uint32_t sh,
                             const char *title, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    if (!src || !sw || !sh || w < 2 || h < 2 || x >= screen_width || y >= screen_height) return;
    uint32_t bar = h / 3 < TITLE_BAR_HEIGHT ? h / 3 : TITLE_BAR_HEIGHT;
    fill_rect(x, y, w, bar + 1, COLOR_DARK_BLUE);
    if (w >= 80 && bar >= 16) draw_ui_string(x + 5, y + 3, title, COLOR_WHITE, w - 10);
    uint32_t left = x, top = y + bar + 1;
    uint32_t right = w > screen_width - x ? screen_width : x + w;
    uint32_t bottom = h > screen_height - y ? screen_height : y + h;
    if (top < bottom && gui_clip_bounds(&left, &top, &right, &bottom)) {
        uint32_t ch = h - bar - 1, bpp = get_bytes_per_pixel(), pitch = get_pitch();
        if (ch) for (uint32_t dy = top; dy < bottom; dy++) {
            uint32_t sy = ((dy - y - bar - 1) * sh) / ch;
            uint32_t sx = ((left - x) * sw) / w, err = ((left - x) * sw) % w;
            uint32_t step = sw / w, rem = sw % w;
            const uint32_t *row = src + sy * sw;
            uint8_t *out = framebuffer + dy * pitch + left * bpp;
            for (uint32_t dx = left; dx < right; dx++, out += bpp) {
                uint32_t p = row[sx];
                for (uint32_t k = 0; k < bpp; k++) out[k] = (uint8_t)(p >> (k * 8));
                sx += step; err += rem;
                if (err >= w) { err -= w; sx++; }
            }
        }
    }
    draw_rect(x, y, w, h, COLOR_DARK_GRAY);
}

// Read the position of the cursor most recently painted on the display.
void gui_get_cursor_position(uint32_t *x, uint32_t *y) {
    *x = saved_cursor_x;
    *y = saved_cursor_y;
}

void begin_gui_redraw() {
    // The cursor lives on the display surface, never in the back buffer.
    hide_mouse_cursor();
    gui_redraw_in_progress = 1;
    if (render_buffer) framebuffer = render_buffer;
    mouse_cursor_drawn_this_cycle = 0;
}

void end_gui_redraw() {
    clear_clip_rect();
    framebuffer = vbe_bga_pageflip_active() ? vbe_bga_visible_buffer() : display_buffer;
    gui_redraw_in_progress = 0;
    mouse_refresh_pending = 0;
    refresh_mouse_cursor();
}

uint8_t gui_redraw_active() {
    return gui_redraw_in_progress;
}

void calculator_input_char(window_t* win, char c) {
    calculator_state_t* calc = (calculator_state_t*)win->data;
    if (!calc) return;

    if (c == 0x03) { // Ctrl+C copies the current display
        clipboard_copy(calc->display, (uint32_t)calc->display_len);
        return;
    }
    if (c == 0x16) { // Ctrl+V pastes digits only
        char pasted[32];
        util_memset(pasted, 0, sizeof(pasted));
        clipboard_paste(pasted, sizeof(pasted));
        for (uint32_t i = 0; pasted[i] && calc->display_len < 30; i++) {
            if (pasted[i] >= '0' && pasted[i] <= '9') {
                if (calc->new_input) {
                    calc->display[0] = pasted[i];
                    calc->display[1] = '\0';
                    calc->display_len = 1;
                    calc->new_input = 0;
                } else {
                    calc->display[calc->display_len++] = pasted[i];
                    calc->display[calc->display_len] = '\0';
                }
            }
        }
        return;
    }

    if (c >= '0' && c <= '9') {
        if (calc->new_input && calc->display_len < 30) {
            if (calc->display_len == 1 && calc->display[0] == '0') {
                calc->display[0] = c;
            } else {
                calc->display[calc->display_len++] = c;
            }
        } else if (calc->display_len < 30) {
            calc->display[calc->display_len++] = c;
        }
    } else if (c == '\b') {
        if (calc->display_len > 1) {
            calc->display[--calc->display_len] = '\0';
        } else {
            calc->display[0] = '0';
            calc->display_len = 1;
        }
    } else if (c == '+' || c == '-' || c == '*' || c == '/') {
        calc->operand = util_atoi(calc->display);
        calc->operation = c;
        calc->new_input = 1;
    } else if (c == '=' || c == '\n') {
        char history_line[32];
        history_line[0] = '\0';
        if (calc->operation) {
            char operand_str[32];
            char op_str[4];
            util_itoa(calc->operand, operand_str, 32);
            op_str[0] = ' ';
            op_str[1] = calc->operation;
            op_str[2] = ' ';
            op_str[3] = '\0';
            util_strlcpy(history_line, operand_str, sizeof(history_line));
            util_strlcat(history_line, op_str, sizeof(history_line));
            util_strlcat(history_line, calc->display, sizeof(history_line));
            util_strlcat(history_line, " = ", sizeof(history_line));
        }
        calc->value = util_atoi(calc->display);
        if (calc->operation == '+') calc->value = calc->operand + calc->value;
        else if (calc->operation == '-') calc->value = calc->operand - calc->value;
        else if (calc->operation == '*') calc->value = calc->operand * calc->value;
        else if (calc->operation == '/') {
            if (calc->value != 0) calc->value = calc->operand / calc->value;
        }
        
        util_itoa(calc->value, calc->display, 30);
        calc->display_len = util_strlen(calc->display);
        if (calc->operation) {
            util_strlcat(history_line, calc->display, sizeof(history_line));
            calculator_push_history(calc, history_line);
        } else {
            calculator_push_history(calc, calc->display);
        }
        calc->operation = 0;
        calc->new_input = 1;
    } else if (c == 'c' || c == 'C') {
        calc->display[0] = '0';
        calc->display[1] = '\0';
        calc->display_len = 1;
        calc->value = 0;
        calc->operand = 0;
        calc->operation = 0;
        calc->new_input = 1;
    }
}

static void draw_calculator_history(window_t* win, calculator_state_t* calc, uint32_t start_y) {
    if (!win || !calc) return;
    win_draw_string(win, 10, start_y, "History:", COLOR_BLACK);
    for (int i = 0; i < calc->history_count && i < 3; i++) {
        win_draw_string(win, 15, start_y + 12 + (uint32_t)(i * 10), calc->history[i], COLOR_DARK_GRAY);
    }
}

void draw_calculator_ui(window_t* win) {
    calculator_state_t* calc = (calculator_state_t*)win->data;
    if (!calc) return;
    
    // Draw display area
    win_fill_rect(win, 10, TITLE_BAR_HEIGHT + 10, win->allocated_width - 20, 30, COLOR_BLACK);
    win_draw_string(win, 15, TITLE_BAR_HEIGHT + 15, calc->display, 0x00FF00);
    
    // Draw buttons
    uint32_t btn_w = 50;
    uint32_t btn_h = 30;
    uint32_t btn_spacing = 5;
    uint32_t start_y = TITLE_BAR_HEIGHT + 50;
    
    // Button labels
    const char* buttons[4][4] = {
        {"7", "8", "9", "/"},
        {"4", "5", "6", "*"},
        {"1", "2", "3", "-"},
        {"C", "0", "=", "+"}
    };
    
    for (int row = 0; row < 4; row++) {
        for (int col = 0; col < 4; col++) {
            uint32_t btn_x = 10 + col * (btn_w + btn_spacing);
            uint32_t btn_y = start_y + row * (btn_h + btn_spacing);
            
            // Button color
            uint32_t btn_color = 0xCCCCCC;
            if (buttons[row][col][0] == 'C' || buttons[row][col][0] == '=') {
                btn_color = 0xFF8888;
            }
            
            win_fill_rect(win, btn_x, btn_y, btn_w, btn_h, btn_color);
            win_draw_rect(win, btn_x, btn_y, btn_w, btn_h, COLOR_BLACK);
            win_draw_string(win, btn_x + 20, btn_y + 10, buttons[row][col], COLOR_BLACK);
        }
    }

    draw_calculator_history(win, calc, start_y + 4 * (btn_h + btn_spacing) + 8);
}

void draw_sound_test_ui(window_t* win) {
    sound_test_state_t* st = (sound_test_state_t*)win->data;
    if (!st) return;
    
    // Draw title
    win_draw_string(win, 20, TITLE_BAR_HEIGHT + 15, "PC Speaker Test", COLOR_BLACK);
    
    // Draw buttons for different tones
    uint32_t btn_w = 100;
    uint32_t btn_h = 40;
    uint32_t btn_spacing = 10;
    uint32_t start_y = TITLE_BAR_HEIGHT + 50;
    
    // Tone frequencies
    const char* tone_names[5] = {"262 Hz", "330 Hz", "392 Hz", "523 Hz", "1047 Hz"};
    uint32_t tone_freqs[5] = {262, 330, 392, 523, 1047};
    
    for (int i = 0; i < 5; i++) {
        uint32_t btn_x = 20 + (i % 2) * (btn_w + btn_spacing);
        uint32_t btn_y = start_y + (i / 2) * (btn_h + btn_spacing);
        
        // Button color
        uint32_t btn_color = (st->selected_tone == i) ? 0x88FF88 : 0xDDDDDD;
        
        win_fill_rect(win, btn_x, btn_y, btn_w, btn_h, btn_color);
        win_draw_rect(win, btn_x, btn_y, btn_w, btn_h, COLOR_BLACK);
        win_draw_string(win, btn_x + 20, btn_y + 15, tone_names[i], COLOR_BLACK);
    }
    
    // Draw play button
    uint32_t play_x = 20;
    uint32_t play_y = start_y + 3 * (btn_h + btn_spacing);
    win_fill_rect(win, play_x, play_y, btn_w * 2 + btn_spacing, btn_h, 0x88FF88);
    win_draw_rect(win, play_x, play_y, btn_w * 2 + btn_spacing, btn_h, COLOR_BLACK);
    win_draw_string(win, play_x + 50, play_y + 15, "PLAY TONE", COLOR_BLACK);
}

void draw_snake_ui(window_t* win) {
    snake_state_t* snake = (snake_state_t*)win->data;
    if (!snake) return;
    
    // Draw game background
    win_fill_rect(win, 5, TITLE_BAR_HEIGHT + 5, win->allocated_width - 10, win->allocated_height - TITLE_BAR_HEIGHT - 10, 0x000000);
    
    // Draw score
    char score_str[32];
    util_itoa(snake->score, score_str, 32);
    win_draw_string(win, 10, TITLE_BAR_HEIGHT + 10, "Score: ", 0xFFFFFF);
    win_draw_string(win, 55, TITLE_BAR_HEIGHT + 10, score_str, 0xFFFFFF);
    
    // Draw snake
    for (int i = 0; i < snake->snake_length; i++) {
        uint32_t x = 20 + snake->snake_x[i] * 10;
        uint32_t y = TITLE_BAR_HEIGHT + 30 + snake->snake_y[i] * 10;
        uint32_t color = (i == 0) ? 0x00FF00 : 0x00AA00; // Head is brighter
        win_fill_rect(win, x, y, 9, 9, color);
    }
    
    // Draw food
    uint32_t food_x = 20 + snake->food_x * 10;
    uint32_t food_y = TITLE_BAR_HEIGHT + 30 + snake->food_y * 10;
    win_fill_rect(win, food_x, food_y, 9, 9, 0xFF0000);
    
    // Draw game over message
    if (snake->game_over) {
        win_draw_string(win, win->allocated_width / 2 - 40, win->allocated_height / 2, "GAME OVER", 0xFFFFFF);
        win_draw_string(win, win->allocated_width / 2 - 60, win->allocated_height / 2 + 15, "Press R to restart", 0xFFFFFF);
    }
}

void draw_pong_ui(window_t* win) {
    pong_state_t* pong = (pong_state_t*)win->data;
    if (!pong) return;
    
    // Draw game background
    win_fill_rect(win, 5, TITLE_BAR_HEIGHT + 5, win->allocated_width - 10, win->allocated_height - TITLE_BAR_HEIGHT - 10, 0x000000);
    
    // Draw center line
    for (int i = 0; i < 30; i++) {
        win_fill_rect(win, win->allocated_width / 2 - 1, TITLE_BAR_HEIGHT + 30 + i * 10, 2, 5, 0xFFFFFF);
    }
    
    // Draw scores
    char score1_str[16], score2_str[16];
    util_itoa(pong->score1, score1_str, 16);
    util_itoa(pong->score2, score2_str, 16);
    win_draw_string(win, win->allocated_width / 4 - 10, TITLE_BAR_HEIGHT + 10, score1_str, 0xFFFFFF);
    win_draw_string(win, win->allocated_width * 3 / 4 - 10, TITLE_BAR_HEIGHT + 10, score2_str, 0xFFFFFF);
    
    // Draw paddles
    win_fill_rect(win, 15, TITLE_BAR_HEIGHT + 30 + pong->paddle1_y * 5, 5, 30, 0xFFFFFF);
    win_fill_rect(win, win->allocated_width - 20, TITLE_BAR_HEIGHT + 30 + pong->paddle2_y * 5, 5, 30, 0xFFFFFF);
    
    // Draw ball
    win_fill_rect(win, 20 + pong->ball_x * 10, TITLE_BAR_HEIGHT + 30 + pong->ball_y * 10, 8, 8, 0xFFFFFF);
    
    // Draw game over message
    if (pong->game_over) {
        win_draw_string(win, win->allocated_width / 2 - 40, win->allocated_height / 2, "GAME OVER", 0xFFFFFF);
        win_draw_string(win, win->allocated_width / 2 - 60, win->allocated_height / 2 + 15, "Press R to restart", 0xFFFFFF);
    }
}

void draw_geometry_dash_ui(window_t* win) {
    geometry_dash_state_t* gd = (geometry_dash_state_t*)win->data;
    if (!gd) return;
    
    // Draw game background
    win_fill_rect(win, 5, TITLE_BAR_HEIGHT + 5, win->allocated_width - 10, win->allocated_height - TITLE_BAR_HEIGHT - 10, 0x000033);
    
    // Draw score
    char score_str[32];
    util_itoa(gd->score, score_str, 32);
    win_draw_string(win, 10, TITLE_BAR_HEIGHT + 10, "Score: ", 0xFFFFFF);
    win_draw_string(win, 55, TITLE_BAR_HEIGHT + 10, score_str, 0xFFFFFF);
    
    // Draw ground line
    win_fill_rect(win, 5, TITLE_BAR_HEIGHT + 250, win->allocated_width - 10, 2, 0xFFFFFF);
    
    // Draw player
    uint32_t player_screen_x = 20 + gd->player_x * 10;
    uint32_t player_screen_y = TITLE_BAR_HEIGHT + 250 - gd->player_y * 5;
    win_fill_rect(win, player_screen_x, player_screen_y, 20, 20, 0x00FF00);
    
    // Draw obstacles (shorter - 10 pixels tall instead of 20)
    for (int i = 0; i < gd->obstacle_count; i++) {
        uint32_t obs_x = 20 + gd->obstacles[i] * 10;
        win_fill_rect(win, obs_x, TITLE_BAR_HEIGHT + 240, 20, 10, 0xFF0000);
    }
    
    // Draw game over message
    if (gd->game_over) {
        win_draw_string(win, win->allocated_width / 2 - 40, win->allocated_height / 2, "GAME OVER", 0xFFFFFF);
        win_draw_string(win, win->allocated_width / 2 - 60, win->allocated_height / 2 + 15, "Press R to restart", 0xFFFFFF);
    }
}

void draw_installer_ui(window_t* win) {
    installer_state_t* st = (installer_state_t*)win->data;
    if (!st) return;

    win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, 0xF4F4F4);
    win_draw_string(win, 16, 14, "Gemini OS Installer", COLOR_BLACK);
    win_draw_string(win, 16, 30, "Clone this running disk to another ATA drive.", COLOR_BLACK);

    uint32_t master_color = (st->target_drive == 0) ? 0xD6E8FF : 0xDDDDDD;
    uint32_t slave_color = (st->target_drive == 1) ? 0xD6E8FF : 0xDDDDDD;

    win_fill_rect(win, 20, 52, 130, 30, master_color);
    win_draw_rect(win, 20, 52, 130, 30, COLOR_BLACK);
    win_draw_string(win, 30, 63, "TARGET: MASTER", COLOR_BLACK);

    win_fill_rect(win, 170, 52, 130, 30, slave_color);
    win_draw_rect(win, 170, 52, 130, 30, COLOR_BLACK);
    win_draw_string(win, 180, 63, "TARGET: SLAVE", COLOR_BLACK);

    uint32_t start_color = st->copying ? 0xBBBBBB : 0x6EDC6E;
    if (st->completed) start_color = 0x79A8FF;
    if (st->error) start_color = 0xFF9999;
    win_fill_rect(win, 20, 130, 200, 40, start_color);
    win_draw_rect(win, 20, 130, 200, 40, COLOR_BLACK);
    win_draw_string(win, 58, 145, st->copying ? "COPYING..." : "START COPY", COLOR_BLACK);

    win_fill_rect(win, 230, 130, 180, 40, 0xCCCCCC);
    win_draw_rect(win, 230, 130, 180, 40, COLOR_BLACK);
    win_draw_string(win, 288, 145, "RESET", COLOR_BLACK);

    uint32_t bar_x = 20;
    uint32_t bar_y = 205;
    uint32_t bar_w = win->allocated_width - 40;
    uint32_t bar_h = 18;
    uint32_t pct = 0;
    if (st->total_sectors > 0) {
        pct = (st->copied_sectors * 100) / st->total_sectors;
        if (pct > 100) pct = 100;
    }
    uint32_t filled = (bar_w * pct) / 100;
    win_fill_rect(win, bar_x, bar_y, bar_w, bar_h, 0xFFFFFF);
    win_draw_rect(win, bar_x, bar_y, bar_w, bar_h, COLOR_BLACK);
    if (filled > 2) {
        win_fill_rect(win, bar_x + 1, bar_y + 1, filled - 2, bar_h - 2, 0x5B8DEF);
    }

    char pct_str[8];
    util_itoa((int)pct, pct_str, 8);
    win_draw_string(win, 20, 232, "Progress: ", COLOR_BLACK);
    win_draw_string(win, 100, 232, pct_str, COLOR_BLACK);
    win_draw_string(win, 124, 232, "%", COLOR_BLACK);

    if (st->error) {
        char lba_str[16];
        util_itoa((int)st->error_lba, lba_str, 16);
        win_draw_string(win, 20, 250, "Status: ERROR", COLOR_RED);
        if (st->error_code == 1) {
            win_draw_string(win, 20, 264, "Read failed at LBA ", COLOR_RED);
        } else if (st->error_code == 2) {
            win_draw_string(win, 20, 264, "Write failed at LBA ", COLOR_RED);
        } else {
            win_draw_string(win, 20, 264, "Target drive protected", COLOR_RED);
        }
        if (st->error_code == 1 || st->error_code == 2) {
            win_draw_string(win, 164, 264, lba_str, COLOR_RED);
        }
    } else if (st->completed) {
        win_draw_string(win, 20, 250, "Status: INSTALL COMPLETE", COLOR_DARK_BLUE);
        win_draw_string(win, 20, 264, "You can now reboot from the target drive.", COLOR_DARK_BLUE);
    } else if (st->copying) {
        win_draw_string(win, 20, 250, "Status: COPYING DISK...", COLOR_DARK_BLUE);
        win_draw_string(win, 20, 264, "Do not power off during installation.", COLOR_DARK_BLUE);
    } else {
        win_draw_string(win, 20, 250, "Status: Ready to install.", COLOR_BLACK);
        win_draw_string(win, 20, 264, "Choose SLAVE for a safe test target.", COLOR_BLACK);
    }
}

void draw_task_manager_ui(window_t* win) {
    task_manager_state_t* tm = (task_manager_state_t*)win->data;
    if (!tm) return;

    win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, 0xF0F0F0);
    win_draw_string(win, 16, 14, "TASK MANAGER", COLOR_BLACK);

    uint32_t table_y = 40;
    uint32_t row_height = 20;

    win_draw_string(win, 16, table_y, "TITLE", COLOR_BLACK);
    win_draw_string(win, 16 + 200, table_y, "STATUS", COLOR_BLACK);
    win_draw_rect(win, 14, table_y - 4, win->allocated_width - 28, row_height + 8, COLOR_BLACK);

    int visible_index = 0;
    for (int i = 0; i < window_count && visible_index < 10; i++) {
        uint32_t y = table_y + row_height + 4 + (visible_index * row_height);
        if (y + row_height > win->allocated_height - 40) break;

        window_t* w = windows[i];
        if (!w->visible && !w->minimized) continue;

        win_draw_string(win, 16, y, w->title, COLOR_BLACK);
        const char* status = w->visible ? "VISIBLE" : "MINIMIZED";
        win_draw_string(win, 16 + 200, y, status, COLOR_BLACK);

        if (visible_index == tm->selected_row) {
            win_draw_rect(win, 14, y - 2, win->allocated_width - 28, row_height, 0x3366FF);
        }
        visible_index++;
    }

    uint32_t btn_y = win->allocated_height - 35;
    uint32_t btn_x = win->allocated_width - 120;
    win_fill_rect(win, btn_x, btn_y, 100, 25, 0xFF9999);
    win_draw_rect(win, btn_x, btn_y, 100, 25, COLOR_BLACK);
    win_draw_string(win, btn_x + 20, btn_y + 8, "CLOSE", COLOR_BLACK);

    uint32_t restart_x = win->allocated_width - 230;
    win_fill_rect(win, restart_x, btn_y, 100, 25, 0x99CCFF);
    win_draw_rect(win, restart_x, btn_y, 100, 25, COLOR_BLACK);
    win_draw_string(win, restart_x + 14, btn_y + 8, "RESTART", COLOR_BLACK);
}

void draw_control_panel_ui(window_t* win) {
    control_panel_state_t* cp = (control_panel_state_t*)win->data;
    if (!cp) return;

    win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, 0xF0F0F0);
    win_draw_string(win, 16, 14, "CONTROL PANEL", COLOR_BLACK);

    // Draw tabs
    const char* tab_names[] = {"SYSTEM", "MOUSE", "SOUND", "DISPLAY", "NETWORK", "DESKTOP"};
    uint32_t tab_width = 80;
    uint32_t tab_height = 30;
    uint32_t tab_x = 10;
    uint32_t tab_y = 40;

    for (int i = 0; i < 6; i++) {
        uint32_t bg_color = (i == cp->selected_tab) ? 0xFFFFFF : 0xD0D0D0;
        win_fill_rect(win, tab_x + (i * tab_width), tab_y, tab_width - 5, tab_height, bg_color);
        win_draw_rect(win, tab_x + (i * tab_width), tab_y, tab_width - 5, tab_height, COLOR_BLACK);
        win_draw_string(win, tab_x + (i * tab_width) + 6, tab_y + 10, tab_names[i], COLOR_BLACK);
    }

    uint32_t content_y = tab_y + tab_height + 10;

    if (cp->selected_tab == 0) {
        // System Information
        win_draw_string(win, 20, content_y, "SYSTEM INFORMATION", COLOR_BLACK);
        win_draw_string(win, 20, content_y + 30, "OS: Gemini OS v1.2", COLOR_BLACK);
        win_draw_string(win, 20, content_y + 50, "Kernel: OK", COLOR_BLACK);
        win_draw_string(win, 20, content_y + 70, "Memory: 16 MB", COLOR_BLACK);
        // Startup app selection
        const char* startup_names[] = {"None", "Terminal", "Editor", "Explorer"};
        const char* sname = "None";
        if (cp->startup_app >= 0 && cp->startup_app < (int)(sizeof(startup_names)/sizeof(startup_names[0]))) {
            sname = startup_names[cp->startup_app];
        }
        win_draw_string(win, 20, content_y + 100, "Startup App:", COLOR_BLACK);
        win_draw_string(win, 160, content_y + 100, sname, COLOR_BLACK);
        // Draw left/right small buttons
        win_fill_rect(win, 130, content_y + 96, 24, 24, 0xCCCCCC);
        win_draw_rect(win, 130, content_y + 96, 24, 24, COLOR_BLACK);
        win_draw_string(win, 138, content_y + 102, "<", COLOR_BLACK);
        win_fill_rect(win, 220, content_y + 96, 24, 24, 0xCCCCCC);
        win_draw_rect(win, 220, content_y + 96, 24, 24, COLOR_BLACK);
        win_draw_string(win, 228, content_y + 102, ">", COLOR_BLACK);

        // Timezone display and controls
        int tz = cp->timezone_offset_minutes;
        int tz_sign = (tz >= 0) ? 1 : -1;
        int tz_abs = tz * tz_sign;
        int tz_h = tz_abs / 60;
        int tz_m = tz_abs % 60;
        char tzbuf[8];
        tzbuf[0] = (tz >= 0) ? '+' : '-';
        tzbuf[1] = '0' + (tz_h / 10);
        tzbuf[2] = '0' + (tz_h % 10);
        tzbuf[3] = ':';
        tzbuf[4] = '0' + (tz_m / 10);
        tzbuf[5] = '0' + (tz_m % 10);
        tzbuf[6] = '\0';

        win_draw_string(win, 20, content_y + 130, "Timezone:", COLOR_BLACK);
        win_draw_string(win, 160, content_y + 130, tzbuf, COLOR_BLACK);
        win_fill_rect(win, 130, content_y + 126, 24, 24, 0xCCCCCC);
        win_draw_rect(win, 130, content_y + 126, 24, 24, COLOR_BLACK);
        win_draw_string(win, 138, content_y + 132, "<", COLOR_BLACK);
        win_fill_rect(win, 220, content_y + 126, 24, 24, 0xCCCCCC);
        win_draw_rect(win, 220, content_y + 126, 24, 24, COLOR_BLACK);
        win_draw_string(win, 228, content_y + 132, ">", COLOR_BLACK);

        // Time format toggle
        win_draw_string(win, 20, content_y + 160, "Time Format:", COLOR_BLACK);
        win_fill_rect(win, 140, content_y + 156, 60, 24, 0xCCCCCC);
        win_draw_rect(win, 140, content_y + 156, 60, 24, COLOR_BLACK);
        if (cp->time_24h) win_draw_string(win, 148, content_y + 162, "24-hour", COLOR_BLACK);
        else win_draw_string(win, 148, content_y + 162, "12-hour", COLOR_BLACK);
    }
    else if (cp->selected_tab == 1) {
        // Mouse Settings
        win_draw_string(win, 20, content_y, "MOUSE SETTINGS", COLOR_BLACK);
        win_draw_string(win, 20, content_y + 30, "Pointer Speed:", COLOR_BLACK);
        
        char speed_str[8];
        util_itoa(cp->mouse_speed, speed_str, 8);
        win_draw_string(win, 140, content_y + 30, speed_str, COLOR_BLACK);
        
        // Draw speed buttons
        win_fill_rect(win, 180, content_y + 25, 30, 25, 0xCCCCCC);
        win_draw_rect(win, 180, content_y + 25, 30, 25, COLOR_BLACK);
        win_draw_string(win, 190, content_y + 33, "-", COLOR_BLACK);
        
        win_fill_rect(win, 220, content_y + 25, 30, 25, 0xCCCCCC);
        win_draw_rect(win, 220, content_y + 25, 30, 25, COLOR_BLACK);
        win_draw_string(win, 230, content_y + 33, "+", COLOR_BLACK);
    }
    else if (cp->selected_tab == 2) {
        // Sound Settings
        win_draw_string(win, 20, content_y, "SOUND SETTINGS", COLOR_BLACK);
        win_draw_string(win, 20, content_y + 30, "Volume:", COLOR_BLACK);
        
        char vol_str[8];
        util_itoa(cp->volume, vol_str, 8);
        win_draw_string(win, 80, content_y + 30, vol_str, COLOR_BLACK);
        win_draw_string(win, 100, content_y + 30, "%", COLOR_BLACK);
        
        // Draw volume bar
        win_fill_rect(win, 20, content_y + 60, 300, 20, 0xFFFFFF);
        win_draw_rect(win, 20, content_y + 60, 300, 20, COLOR_BLACK);
        uint32_t fill_width = (cp->volume * 300) / 100;
        if (fill_width > 0) {
            win_fill_rect(win, 21, content_y + 61, fill_width - 2, 18, 0x5B8DEF);
        }
        
        // Draw volume buttons
        win_fill_rect(win, 330, content_y + 25, 30, 25, 0xCCCCCC);
        win_draw_rect(win, 330, content_y + 25, 30, 25, COLOR_BLACK);
        win_draw_string(win, 340, content_y + 33, "-", COLOR_BLACK);
        
        win_fill_rect(win, 370, content_y + 25, 30, 25, 0xCCCCCC);
        win_draw_rect(win, 370, content_y + 25, 30, 25, COLOR_BLACK);
        win_draw_string(win, 380, content_y + 33, "+", COLOR_BLACK);
    }
    else if (cp->selected_tab == 3) {
        // Display Settings
        win_draw_string(win, 20, content_y, "DISPLAY SETTINGS", COLOR_BLACK);
        // Show current resolution and arrows to change (requires reboot)
        char resbuf[32]; char wbuf[16]; char hbuf[16];
        util_itoa(cp->resolution_width, wbuf, 16);
        util_itoa(cp->resolution_height, hbuf, 16);
        util_strlcpy(resbuf, wbuf, 32);
        util_strlcat(resbuf, "x", 32);
        util_strlcat(resbuf, hbuf, 32);
        win_draw_string(win, 20, content_y + 30, "Resolution:", COLOR_BLACK);
        win_draw_string(win, 160, content_y + 30, resbuf, COLOR_BLACK);
        // Draw left/right small buttons for resolution
        win_fill_rect(win, 130, content_y + 26, 24, 24, 0xCCCCCC);
        win_draw_rect(win, 130, content_y + 26, 24, 24, COLOR_BLACK);
        win_draw_string(win, 138, content_y + 32, "<", COLOR_BLACK);
        win_fill_rect(win, 220, content_y + 26, 24, 24, 0xCCCCCC);
        win_draw_rect(win, 220, content_y + 26, 24, 24, COLOR_BLACK);
        win_draw_string(win, 228, content_y + 32, ">", COLOR_BLACK);
        win_draw_string(win, 20, content_y + 50, "Color Depth: 32-bit", COLOR_BLACK);
        win_draw_string(win, 20, content_y + 70, "(Fixed - requires reboot to change)", COLOR_GRAY);
    }
    else if (cp->selected_tab == 5) {
        const char* accents[]={"Blue","Teal","Purple","Orange"};
        const char* walls[]={"Default","Dusk","Forest"};
        win_draw_string(win,20,content_y,"DESKTOP APPEARANCE",COLOR_BLACK);
        const char* labels[]={"Accent","Wallpaper","High contrast","Large chrome text","Reduced motion"};
        for (int i=0;i<5;i++) {
            uint32_t y=content_y+24+i*32;
            win_fill_rect(win,20,y,420,28,0xDDDDDD);
            win_draw_rect(win,20,y,420,28,0x888888);
            win_draw_string(win,28,y+8,labels[i],COLOR_BLACK);
            const char* value=i==0 ? accents[desktop_preferences.accent & 3] :
                i==1 ? walls[desktop_preferences.wallpaper % 3] :
                (i==2 ? desktop_preferences.high_contrast : i==3 ? desktop_preferences.large_text : desktop_preferences.reduced_motion) ? "On" : "Off";
            win_draw_string(win,230,y+8,value,COLOR_BLACK);
            win_draw_string(win,410,y+8,">",COLOR_BLACK);
        }
    }
    else if (cp->selected_tab == 4) {
        char ipbuf[20], gwbuf[20], dnsbuf[20];
        network_format_ip(cp->net_ip, ipbuf, 20);
        network_format_ip(cp->net_gateway, gwbuf, 20);
        network_format_ip(cp->net_dns, dnsbuf, 20);
        win_draw_string(win, 20, content_y, "NETWORK SETTINGS", COLOR_BLACK);
        win_draw_string(win, 20, content_y + 30, "IP Address:", COLOR_BLACK);
        win_draw_string(win, 140, content_y + 30, ipbuf, COLOR_BLACK);
        win_draw_string(win, 20, content_y + 55, "Gateway:", COLOR_BLACK);
        win_draw_string(win, 140, content_y + 55, gwbuf, COLOR_BLACK);
        win_draw_string(win, 20, content_y + 80, "DNS:", COLOR_BLACK);
        win_draw_string(win, 140, content_y + 80, dnsbuf, COLOR_BLACK);
        win_fill_rect(win, 250, content_y + 26, 24, 24, 0xCCCCCC);
        win_draw_rect(win, 250, content_y + 26, 24, 24, COLOR_BLACK);
        win_draw_string(win, 258, content_y + 32, "+", COLOR_BLACK);
        win_fill_rect(win, 280, content_y + 26, 24, 24, 0xCCCCCC);
        win_draw_rect(win, 280, content_y + 26, 24, 24, COLOR_BLACK);
        win_draw_string(win, 288, content_y + 32, "-", COLOR_BLACK);
        win_draw_string(win, 20, content_y + 110, "Use +/- to adjust last IP octet", COLOR_GRAY);
    }
}

void draw_log_viewer_ui(window_t* win) {
    log_viewer_state_t* lv = (log_viewer_state_t*)win->data;
    if (!lv) return;

    win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, 0x111111);
    win_fill_rect(win, 0, 0, win->allocated_width, 24, 0x333333);
    win_draw_string(win, 12, 8, "KERNEL LOG", COLOR_WHITE);

    const char* log = kernel_log_get();
    int line = 0;
    int visible_top = lv->scroll;
    int visible_bottom = lv->scroll + (int)((win->allocated_height - 40) / 10);
    if (visible_bottom < visible_top + 1) visible_bottom = visible_top + 1;

    const char* start = log;
    const char* p = log;
    while (*p) {
        if (*p == '\n') {
            if (line >= visible_top && line < visible_bottom) {
                char buf[256];
                int len = (int)(p - start);
                if (len > 255) len = 255;
                for (int i = 0; i < len; i++) buf[i] = start[i];
                buf[len] = '\0';
                win_draw_string(win, 10, 32 + (line - visible_top) * 10, buf, COLOR_GREEN);
            }
            line++;
            start = p + 1;
        }
        p++;
    }

    if (*start) {
        if (line >= visible_top && line < visible_bottom) {
            char buf[256];
            int len = 0;
            const char* q = start;
            while (*q && *q != '\n' && len < 255) buf[len++] = *q++;
            buf[len] = '\0';
            win_draw_string(win, 10, 32 + (line - visible_top) * 10, buf, COLOR_GREEN);
        }
    }

    win_draw_string(win, 10, win->allocated_height - 16, "Up/Down keys or mouse wheel to scroll.", COLOR_GRAY);
}

void draw_file_dialog_ui(window_t* win) {
    file_dialog_state_t* fd = (file_dialog_state_t*)win->data;
    if (!fd) return;

    win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, 0xF0F0F0);
    
    const char* title = (fd->mode == 0) ? "OPEN FILE" :
                        fd->overwrite_handle ? "File exists. Click Yes to replace." : "SAVE FILE";
    win_draw_string(win, 16, 14, title, COLOR_BLACK);
    win_draw_string(win, 16, 26, "Folder:", COLOR_DARK_GRAY);
    win_draw_string(win, 68, 26, (fd->current_dir && fd->current_dir->name[0]) ? fd->current_dir->name : "/", COLOR_BLACK);
    
    // Draw file list area
    uint32_t list_y = 40;
    uint32_t list_h = 200;
    win_fill_rect(win, 10, list_y, win->allocated_width - 20, list_h, 0xFFFFFF);
    win_draw_rect(win, 10, list_y, win->allocated_width - 20, list_h, COLOR_BLACK);

    uint32_t up_x = win->allocated_width - 65;
    win_fill_rect(win, up_x, 12, 50, 18, 0xDDDDDD);
    win_draw_rect(win, up_x, 12, 50, 18, COLOR_BLACK);
    win_draw_string(win, up_x + 13, 16, "UP", COLOR_BLACK);
    
    // Draw files in current directory
    if (fd->current_dir) {
        fs_node_t* children[16];
        int count = fs_list_dir(fd->current_dir, children, 16);
        uint32_t row_h = 20;
        for (int i = 0; i < count && i < 10; i++) {
            uint32_t y = list_y + 10 + (i * row_h);
            if (y + row_h > list_y + list_h) break;
            
            const char* icon = (children[i]->type == FS_DIRECTORY) ? "[DIR]" : "[FILE]";
            win_draw_string(win, 20, y, icon, COLOR_BLACK);
            win_draw_string(win, 80, y, children[i]->name, COLOR_BLACK);
            
            if (i == fd->selected_index) {
                win_draw_rect(win, 15, y - 2, win->allocated_width - 30, row_h, 0x3366FF);
            }
        }
    }
    
    // Draw filename input box
    uint32_t input_y = list_y + list_h + 10;
    win_draw_string(win, 10, input_y, "File name:", COLOR_BLACK);
    win_fill_rect(win, 10, input_y + 20, win->allocated_width - 20, 25, 0xFFFFFF);
    win_draw_rect(win, 10, input_y + 20, win->allocated_width - 20, 25, COLOR_BLACK);
    win_draw_string(win, 15, input_y + 28, fd->filename, COLOR_BLACK);
    
    // Draw Open/Save and Cancel buttons
    uint32_t btn_y = input_y + 55;
    const char* btn_text = (fd->mode == 0) ? "Open" : fd->overwrite_handle ? "Yes" : "Save";
    
    win_fill_rect(win, win->allocated_width - 120, btn_y, 50, 30, 0x5B8DEF);
    win_draw_rect(win, win->allocated_width - 120, btn_y, 50, 30, COLOR_BLACK);
    win_draw_string(win, win->allocated_width - 110, btn_y + 10, btn_text, COLOR_WHITE);
    
    win_fill_rect(win, win->allocated_width - 60, btn_y, 50, 30, 0xCCCCCC);
    win_draw_rect(win, win->allocated_width - 60, btn_y, 50, 30, COLOR_BLACK);
    win_draw_string(win, win->allocated_width - 50, btn_y + 10, "Cancel", COLOR_BLACK);
}

void draw_confirm_dialog_ui(window_t* win) {
    confirm_dialog_state_t* cd = (confirm_dialog_state_t*)win->data;
    if (!cd) return;

    win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, 0xF0F0F0);
    win_draw_string(win, 16, 14, "CONFIRM", COLOR_BLACK);
    
    // Draw message
    win_draw_string(win, 20, 50, cd->message, COLOR_BLACK);
    
    // Draw Yes and No buttons
    uint32_t btn_y = 100;
    
    win_fill_rect(win, win->allocated_width - 120, btn_y, 50, 30, 0x5B8DEF);
    win_draw_rect(win, win->allocated_width - 120, btn_y, 50, 30, COLOR_BLACK);
    win_draw_string(win, win->allocated_width - 105, btn_y + 10, "Yes", COLOR_WHITE);
    
    win_fill_rect(win, win->allocated_width - 60, btn_y, 50, 30, 0xCCCCCC);
    win_draw_rect(win, win->allocated_width - 60, btn_y, 50, 30, COLOR_BLACK);
    win_draw_string(win, win->allocated_width - 45, btn_y + 10, "No", COLOR_BLACK);
}

void draw_properties_dialog_ui(window_t* win) {
    properties_dialog_state_t* pd = (properties_dialog_state_t*)win->data;
    if (!pd || !pd->node) return;

    win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, 0xF0F0F0);
    win_draw_string(win, 16, 14, "PROPERTIES", COLOR_BLACK);
    
    // Draw properties
    uint32_t y = 50;
    win_draw_string(win, 20, y, "Name: ", COLOR_BLACK);
    win_draw_string(win, 80, y, pd->node->name, COLOR_BLACK);
    
    y += 30;
    const char* type_str = (pd->node->type == FS_DIRECTORY) ? "Directory" : "File";
    win_draw_string(win, 20, y, "Type: ", COLOR_BLACK);
    win_draw_string(win, 80, y, type_str, COLOR_BLACK);
    
    y += 30;
    if (pd->node->type == FS_FILE) {
        char size_str[32];
        util_itoa(pd->node->size, size_str, 32);
        win_draw_string(win, 20, y, "Size: ", COLOR_BLACK);
        win_draw_string(win, 80, y, size_str, COLOR_BLACK);
        win_draw_string(win, 120, y, " bytes", COLOR_BLACK);
    }
    
    y += 30;
    win_draw_string(win, 20, y, "Close to exit", COLOR_GRAY);
}
