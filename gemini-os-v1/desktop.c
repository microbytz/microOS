#include "compositor_rect.h"
#include "pixel_blit.h"
#include "desktop.h"
#include "gui.h"
#include "vesa.h"
#include "util.h"
#include "pmm.h"
#include "mouse.h"
#include "fs.h"
#include "ata.h"
#include "keyboard.h"
#include "process.h"
#include "user_profile.h"
#include "icon_data.h"
#include "gemini_exe.h"
#include "network.h"
#include "dhcp.h"
#include "http.h"
#include "browser.h"

extern volatile uint32_t timer_ticks;

void terminal_print(window_t* win, const char* s);

// Global variable to track pending deletion for confirmation dialog
static void launch_delete_confirmation(fs_node_t* node, const char* message);
static uint32_t approved_launch_handle;

// Get the focused window
window_t* get_focused_window() {
    for (int i = window_count - 1; i >= 0; i--) {
        if (windows[i]->visible && windows[i]->focused) {
            return windows[i];
        }
    }
    return NULL;
}

// Helper: case-insensitive suffix check (e.g. ".BMP")
static int str_ends_with(const char* name, const char* ext) {
    int nlen = util_strlen(name);
    int elen = util_strlen(ext);
    if (nlen < elen) return 0;
    int i;
    for (i = 0; i < elen; i++) {
        char a = name[nlen - elen + i];
        char b = ext[i];
        if (a >= 'a' && a <= 'z') a -= 32;
        if (b >= 'a' && b <= 'z') b -= 32;
        if (a != b) return 0;
    }
    return 1;
}

static void write_le32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static void write_le16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

// Desktop icons
desktop_icon_t icons[] = {
    {"COMPUTER", 0, 0, 0, 0, 0, 0},
    {"DOCS", 0, 0, 0, 1, 1, 0},
    {"PICS", 0, 0, 0, 2, 2, 0},
    {"INSTALLER", 0, 0, 0, 3, 3, 0},
    {"STUDIO", 0, 0, 0, 4, 4, 0}
};
#define DESKTOP_ICON_COUNT ((int)(sizeof(icons) / sizeof(icons[0])))
#define DESKTOP_STUDIO_ICON 4

// Layout constants
#define START_MENU_WIDTH 250
#define START_MENU_HEIGHT 300 // Fixed height, will scroll
#define START_MENU_MAX_VISIBLE_ITEMS 10
#define START_MENU_ITEM_HEIGHT 30
#define START_BUTTON_WIDTH 76
#define START_BUTTON_HEIGHT 44
#define TASKBAR_HEIGHT 68
#define TASKBAR_SIDE_MARGIN 16
#define TASKBAR_BOTTOM_INSET 8
#define TASKBAR_CORNER_RADIUS 26
#define INSTALLER_CLONE_SECTORS 49152

// Taskbar state
taskbar_t taskbar = {0, 0, START_BUTTON_WIDTH, START_BUTTON_HEIGHT, 0, 0, 0, 0};

#include "desktop_polish.h"
#include "app_store.h"
#include "appget.h"
desktop_preferences_t desktop_preferences = {0x44534B31u, 0, 0, 0, 0, 0};
uint32_t desktop_accent(void) {
    static const uint32_t colors[] = {0x2F80ED,0x16846B,0x8255C7,0xB65C18};
    return desktop_preferences.high_contrast ? 0xFFFF00 : colors[desktop_preferences.accent & 3];
}
static void desktop_preferences_load(void) {
    fs_node_t* f=fs_find_child(fs_get_root(),"DESKTOP.CFG");
    if (f && f->data && f->size == sizeof(desktop_preferences)) {
        desktop_preferences_t p;
        memcpy(&p,f->data,sizeof(p));
        if (p.magic == 0x44534B31u && p.accent < 4 && p.wallpaper < 3 &&
            p.high_contrast < 2 && p.large_text < 2 && p.reduced_motion < 2) desktop_preferences=p;
    }
}
static int desktop_preferences_save(void) {
    fs_node_t* f=fs_find_child(fs_get_root(),"DESKTOP.CFG");
    if (!f) f=fs_create_file(fs_get_root(),"DESKTOP.CFG",sizeof(desktop_preferences));
    if (!f || !f->data || f->allocated_size < sizeof(desktop_preferences)) return 0;
    memcpy(f->data,&desktop_preferences,sizeof(desktop_preferences));
    f->size=sizeof(desktop_preferences); fs_mark_dirty(f); return fs_sync()==0;
}
static window_t* dragging_window = 0;
static int dragging_icon_index = -1;
static int32_t drag_offset_x = 0;
static int32_t drag_offset_y = 0;

// ring-3 app content drag: which app window owns the held button, plus
// last-press info for double-click detection inside the content area.
static window_t* app_drag_window = 0;
static uint8_t app_drag_button = 0;
static window_t* app_last_win = 0;
static uint32_t app_last_tick = 0;
static int32_t app_last_x = 0, app_last_y = 0;

static uint32_t min_u32(uint32_t a, uint32_t b) {
    return (a < b) ? a : b;
}

static void fill_rounded_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t radius, uint32_t color) {
    if (w == 0 || h == 0) return;

    if (radius * 2 > w) radius = w / 2;
    if (radius * 2 > h) radius = h / 2;

    if (radius == 0) {
        fill_rect(x, y, w, h, color);
        return;
    }

    fill_rect(x + radius, y, w - (radius * 2), h, color);
    fill_rect(x, y + radius, radius, h - (radius * 2), color);
    fill_rect(x + w - radius, y + radius, radius, h - (radius * 2), color);

    uint32_t rr = radius * radius;
    for (uint32_t dy = 0; dy < radius; dy++) {
        for (uint32_t dx = 0; dx < radius; dx++) {
            if ((dx * dx) + (dy * dy) > rr) continue;
            set_pixel(x + radius - 1 - dx, y + radius - 1 - dy, color);
            set_pixel(x + w - radius + dx, y + radius - 1 - dy, color);
            set_pixel(x + radius - 1 - dx, y + h - radius + dy, color);
            set_pixel(x + w - radius + dx, y + h - radius + dy, color);
        }
    }
}

static void draw_rounded_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t radius, uint32_t fill_color, uint32_t border_color) {
    if (w == 0 || h == 0) return;
    fill_rounded_rect(x, y, w, h, radius, border_color);
    if (w > 2 && h > 2) {
        fill_rounded_rect(x + 1, y + 1, w - 2, h - 2, (radius > 0) ? radius - 1 : 0, fill_color);
    }
}
static uint8_t drag_redraw_counter = 0;
static window_t* dragging_file_source = 0;
static fs_node_t* dragging_file_node = 0;

// Window resizing state
static window_t* resizing_window = 0;
static int window_alive(window_t* w);
static int resize_edge = 0; // 1=right, 2=bottom, 3=bottom-right, 4=left, 5=top, 6=top-left, 7=top-right, 8=bottom-left
static int32_t resize_start_x = 0;
static int32_t resize_start_y = 0;
static uint32_t resize_start_width = 0;
static uint32_t resize_start_height = 0;

// Double-click detection
static window_t* last_clicked_window = 0;
static uint32_t last_click_tick = 0;
static uint32_t last_click_x = 0;
static uint32_t last_click_y = 0;

// Retained character grid for repaintable/scrollback-capable consoles.
#define CON_GRID_ROWS 96
#define CON_GRID_COLS 128

// Application specific state structures
typedef struct {
    char input_buffer[128];
    int input_len;
    uint32_t cursor_col;
    uint32_t cursor_row;
    fs_node_t* current_dir;
    char history[16][128];
    int history_count;
    int history_pos;
    uint8_t escape_state;
    uint8_t escape_param_len;   // digits/';' seen in a CSI sequence (bounded)
    // VT100 output parser state (CSI sequences written to the console).
    uint8_t  ansi_state;        // 0 = normal text, 1 = saw ESC, 2 = in CSI params
    uint8_t  ansi_np;           // param index being accumulated (bounded by 8)
    uint8_t  ansi_priv;         // '?' private marker seen
    uint16_t ansi_params[8];
    uint32_t ansi_saved_row;
    uint32_t ansi_saved_col;
    // Retained cell grid (use_grid): every write mirrors into grid[] so the
    // window can repaint after resize/maximize and offer scrollback.
    uint8_t  use_grid;
    uint32_t con_color;         // fg color used for repaint
    int      g_lines;           // deepest line index + 1 (<= CON_GRID_ROWS)
    int      view_off;          // lines scrolled up from bottom for viewing
    char     grid[CON_GRID_ROWS][CON_GRID_COLS];
} terminal_state_t;

typedef struct {
    int cursor_col;
    int cursor_row;
    char buffer[4096];
    int buffer_len;
    fs_node_t* file;
    uint8_t autosave_enabled;
    uint32_t last_save_ticks;
    uint32_t autosave_interval; // ticks between autosaves
    char autosave_filename[64];
    // Undo/redo history
    char undo_stack[10][4096];
    int undo_len[10];
    int undo_pos;
    int undo_count;
    char redo_stack[10][4096];
    int redo_len[10];
    int redo_pos;
    int redo_count;
    // Search functionality
    char search_query[128];
    int search_query_len;
    int search_mode; // 0=off, 1=active
    int search_result_pos;
} editor_state_t;

typedef struct {
    fs_node_t* current_dir;
    uint8_t creating_file;
    char new_file_name[16];
    int name_len;
    // File operations state
    uint8_t operation_mode; // 0=normal, 1=copy, 2=move, 3=delete
    fs_node_t* selected_node;
    char operation_buffer[16];
    int operation_len;
    // View mode: 0=icon grid, 1=details list
    uint8_t view_mode;
    // Scroll: list mode = first visible item index; grid mode = first
    // visible row (items start at scroll*4). Reset on cd/view toggle.
    int scroll;
    uint8_t sort_mode, context_open;
    uint32_t context_x, context_y;
    uint8_t esc_state;      // scroll-key escape parsing (ESC [ A/B/5~/6~/H/F)
} explorer_data_t;

// Calculator state (forward declaration, actual definition in gui.c)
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

// Notepad state
typedef struct {
    char buffer[4096];
    int buffer_len;
    int cursor_row;
    int cursor_col;
    uint8_t autosave_enabled;
    uint32_t last_save_ticks;
    uint32_t autosave_interval;
    char autosave_filename[64];
} notepad_state_t;

// Sound test state
typedef struct {
    int selected_tone;
} sound_test_state_t;

// Snake game state
typedef struct {
    int snake_x[100];
    int snake_y[100];
    int snake_length;
    int direction; // 0=up, 1=right, 2=down, 3=left
    int food_x;
    int food_y;
    int game_over;
    int score;
    int running;
} snake_state_t;

// Pong game state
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

// Geometry Dash game state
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

typedef struct {
    fs_node_t* file;
    int bpp;
    int width;
    int height;
    int row_bytes;
    uint32_t pixel_offset;
} bmp_viewer_state_t;

#define EXPLORER_GRID_W 120
#define EXPLORER_GRID_H 100

typedef struct {
    uint8_t creating_file;
    char new_file_name[16];
    int name_len;
} explorer_state_t;

typedef struct {
    uint32_t magic;
    uint32_t version;
    int mouse_speed;
    int volume;
    int selected_tab;
    int startup_app;
    int timezone_offset_minutes;
    uint8_t time_format_24h;
    uint32_t resolution_width;
    uint32_t resolution_height;
    uint32_t net_ip;
    uint32_t net_gateway;
    uint32_t net_dns;
} system_settings_t;

#define SYSTEM_SETTINGS_MAGIC 0x53455431
#define SYSTEM_SETTINGS_VERSION 2
#define SYSTEM_SETTINGS_FILENAME "SYSTEM.CFG"

static system_settings_t system_settings = {
    SYSTEM_SETTINGS_MAGIC, SYSTEM_SETTINGS_VERSION, 6, 50, 0, 0, 0, 1, 1024, 768,
    NET_IP_DEFAULT, NET_GATEWAY_DEFAULT, NET_DNS_DEFAULT
};

static int net_addr_sane(uint32_t v) {
    /* A /24 host address must have a non-zero last octet; masked values
       like 10.0.0.0 indicate corruption, not a usable address. */
    return v != 0 && (v & 0xFFu) != 0;
}

static fs_node_t* find_or_create_system_settings_file(void) {
    fs_node_t* root = fs_get_root();
    if (!root) return 0;
    fs_node_t* file = fs_find_child(root, SYSTEM_SETTINGS_FILENAME);
    if (!file) {
        file = fs_create_file(root, SYSTEM_SETTINGS_FILENAME, sizeof(system_settings_t));
        if (file) {
            if (file->allocated_size >= sizeof(system_settings_t) && file->data) {
                util_memset(file->data, 0, file->allocated_size);
            }
        }
    }
    return file;
}

static void settings_apply_to_state(control_panel_state_t* cp) {
    if (!cp) return;
    user_profile_t* profile = user_profile_get_current();
    if (profile) {
        cp->mouse_speed = profile->mouse_speed;
        cp->volume = profile->volume;
        cp->selected_tab = profile->selected_tab;
        cp->startup_app = profile->startup_app;
        cp->timezone_offset_minutes = profile->timezone_offset_minutes;
        cp->time_24h = profile->time_format_24h;
        cp->resolution_width = (int)get_screen_width();
        cp->resolution_height = (int)get_screen_height();
    } else {
        // Fallback to global settings if no user profile
        cp->mouse_speed = system_settings.mouse_speed;
        cp->volume = system_settings.volume;
        cp->selected_tab = system_settings.selected_tab;
        cp->startup_app = system_settings.startup_app;
        cp->timezone_offset_minutes = system_settings.timezone_offset_minutes;
        cp->time_24h = system_settings.time_format_24h;
        cp->resolution_width = (int)system_settings.resolution_width;
        cp->resolution_height = (int)system_settings.resolution_height;
        cp->net_ip = system_settings.net_ip;
        cp->net_gateway = system_settings.net_gateway;
        cp->net_dns = system_settings.net_dns;
    }
    cp->net_ip = system_settings.net_ip ? system_settings.net_ip : NET_IP_DEFAULT;
    cp->net_gateway = system_settings.net_gateway ? system_settings.net_gateway : NET_GATEWAY_DEFAULT;
    cp->net_dns = system_settings.net_dns ? system_settings.net_dns : NET_DNS_DEFAULT;
}

static void settings_capture_from_state(const control_panel_state_t* cp) {
    if (!cp) return;
    user_profile_t* profile = user_profile_get_current();
    if (profile) {
        profile->mouse_speed = cp->mouse_speed;
        profile->volume = cp->volume;
        profile->selected_tab = cp->selected_tab;
        profile->startup_app = cp->startup_app;
        profile->timezone_offset_minutes = cp->timezone_offset_minutes;
        profile->time_format_24h = cp->time_24h;
        user_profile_save();
    } else {
        // Fallback to global settings if no user profile
        system_settings.mouse_speed = cp->mouse_speed;
        system_settings.volume = cp->volume;
        system_settings.selected_tab = cp->selected_tab;
        system_settings.startup_app = cp->startup_app;
        system_settings.timezone_offset_minutes = cp->timezone_offset_minutes;
        system_settings.time_format_24h = cp->time_24h;
    }

    // Persist resolution choice to global system settings (always persisted)
    system_settings.resolution_width = (uint32_t)cp->resolution_width;
    system_settings.resolution_height = (uint32_t)cp->resolution_height;
    int network_changed = system_settings.net_ip != cp->net_ip ||
                          system_settings.net_gateway != cp->net_gateway ||
                          system_settings.net_dns != cp->net_dns;
    system_settings.net_ip = net_addr_sane(cp->net_ip) ? cp->net_ip : NET_IP_DEFAULT;
    system_settings.net_gateway = net_addr_sane(cp->net_gateway) ? cp->net_gateway : NET_GATEWAY_DEFAULT;
    system_settings.net_dns = net_addr_sane(cp->net_dns) ? cp->net_dns : NET_DNS_DEFAULT;

    network_config_t ncfg;
    ncfg.ip = cp->net_ip;
    ncfg.gateway = cp->net_gateway;
    ncfg.dns = cp->net_dns;
    ncfg.netmask = IP_ADDR(255, 255, 255, 0);
    if (network_changed && net_addr_sane(ncfg.ip) && net_addr_sane(ncfg.gateway) && net_addr_sane(ncfg.dns)) {
        if (dhcp_persistent_enabled()) dhcp_set_persistent(0);
        dhcp_stop();
        network_set_config(&ncfg);
        network_apply_config();
    }
    // Save to global file
    fs_node_t* file = find_or_create_system_settings_file();
    if (!file || !file->data) return;
    system_settings.magic = SYSTEM_SETTINGS_MAGIC;
    system_settings.version = SYSTEM_SETTINGS_VERSION;
    if (file->allocated_size < sizeof(system_settings_t)) return;
    util_memset(file->data, 0, file->allocated_size);
    memcpy(file->data, &system_settings, sizeof(system_settings_t));
    file->size = sizeof(system_settings_t);
    fs_mark_dirty(file);
    fs_sync();
}

static void settings_save(void) {
    user_profile_save();
}

static void settings_load(void) {
    desktop_preferences_load();
    user_profile_load_current();
    fs_node_t* file = find_or_create_system_settings_file();
    if (file && file->data && file->size >= sizeof(system_settings_t)) {
        memcpy(&system_settings, file->data, sizeof(system_settings_t));
        if (system_settings.magic != SYSTEM_SETTINGS_MAGIC) {
            /* Not our blob â€” restore factory defaults for every field.
               Previously only magic/version were fixed, so garbage net
               values propagated into net_config at runtime. */
            system_settings.mouse_speed = 6;
            system_settings.volume = 50;
            system_settings.selected_tab = 0;
            system_settings.startup_app = 0;
            system_settings.timezone_offset_minutes = 0;
            system_settings.time_format_24h = 1;
            system_settings.resolution_width = 1024;
            system_settings.resolution_height = 768;
            system_settings.net_ip = NET_IP_DEFAULT;
            system_settings.net_gateway = NET_GATEWAY_DEFAULT;
            system_settings.net_dns = NET_DNS_DEFAULT;
            system_settings.magic = SYSTEM_SETTINGS_MAGIC;
            system_settings.version = SYSTEM_SETTINGS_VERSION;
        } else if (system_settings.version < 2 ||
                   !net_addr_sane(system_settings.net_ip) ||
                   !net_addr_sane(system_settings.net_gateway) ||
                   !net_addr_sane(system_settings.net_dns)) {
            system_settings.net_ip = NET_IP_DEFAULT;
            system_settings.net_gateway = NET_GATEWAY_DEFAULT;
            system_settings.net_dns = NET_DNS_DEFAULT;
            system_settings.version = SYSTEM_SETTINGS_VERSION;
        }
    }
    network_config_t ncfg;
    ncfg.ip = net_addr_sane(system_settings.net_ip) ? system_settings.net_ip : NET_IP_DEFAULT;
    ncfg.gateway = net_addr_sane(system_settings.net_gateway) ? system_settings.net_gateway : NET_GATEWAY_DEFAULT;
    ncfg.dns = net_addr_sane(system_settings.net_dns) ? system_settings.net_dns : NET_DNS_DEFAULT;
    ncfg.netmask = IP_ADDR(255, 255, 255, 0);
    network_set_config(&ncfg);
}

#define EXPLORER_GRID_W 120
#define EXPLORER_GRID_H 100

#define TERM_MAX_ROWS 30
#define TERM_MAX_COLS 80

static window_t* find_window_at(uint32_t x, uint32_t y) {
    for (int i = window_count - 1; i >= 0; i--) {
        window_t* win = windows[i];
        if (!win->visible) continue;
        if (x >= win->x && x < win->x + win->width &&
            y >= win->y && y < win->y + win->height) {
            return win;
        }
    }
    return 0;
}

static void launch_studio(void);

static void snap_icon_to_grid(int index) {
    icons[index].x = DESKTOP_GRID_PADDING + (icons[index].grid_x * DESKTOP_GRID_SIZE);
    icons[index].y = DESKTOP_GRID_PADDING + (icons[index].grid_y * DESKTOP_GRID_SIZE);
}

void init_desktop() {
    serial_write_string("[desktop] UI build active\r\n");
    
    // Initialize user profile system
    user_profile_init();
    
    settings_load();
    // Keep the desktop visible on boot while the UI is being tuned.
    // Startup apps can still be launched manually from the Start menu.
    system_settings.startup_app = 0;

    // Start from a clean desktop surface on every boot so no stale window
    // state can cover the wallpaper while we are tuning the new UI.
    util_memset(windows, 0, sizeof(windows));
    window_count = 0;
    taskbar.start_menu_open = 0;
    taskbar.volume_popup_open = 0;
    taskbar.start_menu_scroll = 0;

    for (int i = 0; i < DESKTOP_ICON_COUNT; i++) snap_icon_to_grid(i);
    uint32_t screen_w = get_screen_width();
    uint32_t screen_h = get_screen_height();
    taskbar.start_button_x = TASKBAR_SIDE_MARGIN + 10;
    taskbar.start_button_y = screen_h - TASKBAR_HEIGHT + 8;
    taskbar.start_button_width = START_BUTTON_WIDTH;
    taskbar.start_button_height = START_BUTTON_HEIGHT;
    taskbar.clock_x = screen_w - 160;
    taskbar.clock_y = screen_h - TASKBAR_HEIGHT + 14;
    taskbar.height = TASKBAR_HEIGHT;
    serial_write_string("[desktop] window_count=");
    serial_write_hex((uint32_t)window_count);
    serial_write_string("\r\n");
    gui_request_full_redraw();
}

volatile uint8_t gui_full_redraw = 0;
static volatile uint8_t gui_taskbar_dirty = 0;

void gui_request_full_redraw(void) {
    extern volatile uint8_t gui_redraw_requested;
    gui_full_redraw = 1;
    gui_redraw_requested = 1;
}

void gui_request_window_redraw(window_t* win) {
    extern volatile uint8_t gui_redraw_requested;
    if (win) {
        win->dirty = 1;
    }
    gui_redraw_requested = 1;
}

void gui_request_taskbar_redraw(void) {
    extern volatile uint8_t gui_redraw_requested;
    gui_taskbar_dirty = 1;
    gui_redraw_requested = 1;
}

// Damage rectangles use screen coordinates. Full repaint is reserved for
// initialization, wallpaper changes and unclassified legacy requests.
#define GUI_MAX_DAMAGE 32
typedef comp_damage_rect_t gui_damage_t;
static gui_damage_t damage[GUI_MAX_DAMAGE];
static int damage_count;
#ifdef GEMINI_COMPOSITOR_STATS
static uint32_t compositor_stat_frames;
static uint32_t compositor_stat_regions;
static uint32_t compositor_stat_pixels;

void gui_get_compositor_stats(uint32_t *frames, uint32_t *regions, uint32_t *pixels) {
    if (frames) *frames = compositor_stat_frames;
    if (regions) *regions = compositor_stat_regions;
    if (pixels) *pixels = compositor_stat_pixels;
}
#endif

void gui_request_damage(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    uint32_t sw = get_screen_width(), sh = get_screen_height();
    if (!w || !h || x >= sw || y >= sh) return;
    if (w > sw - x) w = sw - x;
    if (h > sh - y) h = sh - y;
    uint8_t full = gui_full_redraw;
    damage_count = (int)comp_damage_add(damage, (uint32_t)damage_count,
                                        GUI_MAX_DAMAGE, sw, sh,
                                        x, y, w, h, &full);
    if (full) gui_full_redraw = 1;
    extern volatile uint8_t gui_redraw_requested;
    gui_redraw_requested = 1;
}
// Shadows extend beyond the opaque window bounds.
void gui_request_window_damage(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    uint32_t sw = get_screen_width(), sh = get_screen_height();
    if (x >= sw || y >= sh || !w || !h) return;
    if (w > sw - x) w = sw - x;
    if (h > sh - y) h = sh - y;
    uint32_t left = x > 3 ? x - 3 : 0, top = y > 2 ? y - 2 : 0;
    uint32_t right = x + w, bottom = y + h;
    right += sw - right < 7 ? sw - right : 7;
    bottom += sh - bottom < 7 ? sh - bottom : 7;
    gui_request_damage(left, top, right - left, bottom - top);
}

static void damage_window(window_t *win) {
    if (win) gui_request_window_damage(win->x, win->y, win->width, win->height);
}

static void damage_start_menu(void);
typedef struct { uint32_t x, y, w, h; } effect_rect_t;
typedef struct {
    int active;
    window_t *window;
    uint16_t generation;
    uint32_t start, sw, sh, pages;
    uint32_t *pixels;
    char title[32];
    effect_rect_t from, to, current;
} window_effect_t;
static window_effect_t window_effect;
static int menu_fading;
static uint32_t menu_fade_start;
static effect_rect_t hover_rect;
static int hover_valid;
extern volatile uint32_t frame_clock_ticks;
#define EFFECT_TICKS 16u

static effect_rect_t window_rect(window_t *w) {
    return (effect_rect_t){w->x, w->y, w->width, w->height};
}
static void damage_effect(effect_rect_t r) {
    gui_request_window_damage(r.x, r.y, r.w, r.h);
}
static void cancel_window_effect(void) {
    if (!window_effect.active) return;
    damage_effect(window_effect.current);
    damage_effect(window_effect.to);
    if (window_effect.window && window_effect.window->slot_used &&
        window_effect.window->generation == window_effect.generation)
        damage_window(window_effect.window);
    window_effect.active = 0;
}
static int effect_hides_window(window_t *win) {
    return window_effect.active && window_effect.window == win &&
           win->generation == window_effect.generation;
}
static effect_rect_t tab_rect(window_t *win) {
    uint32_t x = taskbar.start_button_x + taskbar.start_button_width + 38;
    for (int i = 0; i < window_count; i++) {
        if (windows[i] == win) break;
        if (windows[i]->visible || windows[i]->minimized) x += TASKBAR_TAB_WIDTH + 8;
    }
    return (effect_rect_t){x, taskbar.start_button_y + 4, TASKBAR_TAB_WIDTH,
                           taskbar.start_button_height - 8};
}
static void start_window_effect(window_t *win, effect_rect_t from, effect_rect_t to) {
    if (desktop_preferences.reduced_motion || gui_redraw_active() || !win || !win->framebuffer ||
        !win->allocated_width || !win->allocated_height) return;
    uint32_t sw = win->allocated_width, sh = win->allocated_height;
    if (sw > 0xFFFFFFFFu / 4 / sh) return;
    uint32_t bytes = sw * sh * 4, pages = bytes / PAGE_SIZE + (bytes % PAGE_SIZE != 0);
    cancel_window_effect();
    if (pages > window_effect.pages) {
        if (window_effect.pixels) pmm_free_pages(window_effect.pixels, window_effect.pages);
        window_effect.pixels = pmm_alloc_pages(pages);
        window_effect.pages = window_effect.pixels ? pages : 0;
    }
    if (!window_effect.pixels) return;
    for (uint32_t row = 0; row < sh; row++)
        pixel_copy_bytes(window_effect.pixels + row * sw,
                         win->framebuffer + row * win->stride, sw * 4);
    pixel_copy_bytes(window_effect.title, win->title, sizeof(window_effect.title));
    window_effect.title[31] = 0;
    window_effect.window = win; window_effect.generation = win->generation;
    window_effect.sw = sw; window_effect.sh = sh;
    window_effect.from = from; window_effect.to = to; window_effect.current = from;
    window_effect.start = frame_clock_ticks; window_effect.active = 1;
    damage_effect(from); damage_effect(to);
}
static void animate_maximize(window_t *win) {
    effect_rect_t to = win->maximized ?
        (effect_rect_t){win->old_x, win->old_y, win->old_width, win->old_height} :
        (effect_rect_t){0, 0, get_screen_width(), get_screen_height() - taskbar.height};
    start_window_effect(win, window_rect(win), to);
}
static uint32_t effect_lerp(uint32_t a, uint32_t b, uint32_t t) {
    return (uint32_t)((int32_t)a + ((int32_t)b - (int32_t)a) * (int32_t)t / 256);
}
static int point_in_rect(uint32_t x, uint32_t y, effect_rect_t r) {
    return x >= r.x && y >= r.y && x - r.x < r.w && y - r.y < r.h;
}
int desktop_hover_matches(uint32_t x, uint32_t y) {
    return hover_valid && hover_rect.x == x && hover_rect.y == y;
}
static int find_hover(uint32_t x, uint32_t y, effect_rect_t *out) {
    uint32_t sh = get_screen_height(), sw = get_screen_width();
    effect_rect_t r = {taskbar.start_button_x, taskbar.start_button_y,
                       taskbar.start_button_width, taskbar.start_button_height};
    if (point_in_rect(x, y, r)) { *out = r; return 1; }
    if (taskbar.start_menu_open && sh >= taskbar.height + START_MENU_HEIGHT + 8) {
        uint32_t mx = TASKBAR_SIDE_MARGIN, my = sh - taskbar.height - START_MENU_HEIGHT - 8;
        if (x >= mx + 6 && x < mx + START_MENU_WIDTH - 6 && y >= my + 36 && y < my + 36 + 8*32) {
            uint32_t row = (y - my - 36) / 32;
            if (row < 8) {
                *out = (effect_rect_t){mx + 6, my + 36 + row * 32, START_MENU_WIDTH - 12, 28};
                return 1;
            }
        }
    }
    if (y >= sh - taskbar.height) {
        for (int i = 0; i < window_count; i++) {
            window_t *w = windows[i];
            if (!w->visible && !w->minimized) continue;
            r = tab_rect(w);
            if (r.x + r.w > sw - 138 - TASKBAR_SIDE_MARGIN) break;
            if (point_in_rect(x, y, r)) { *out = r; return 1; }
        }
        return 0;
    }
    window_t *w = find_window_at(x, y);
    if (!w || y >= w->y + TITLE_BAR_HEIGHT) return 0;
    uint32_t bx = w->x + w->width - CLOSE_BUTTON_SIZE - CLOSE_BUTTON_MARGIN - 1;
    uint32_t by = w->y + CLOSE_BUTTON_MARGIN + 1;
    for (int i = 0; i < 3; i++) {
        r = (effect_rect_t){bx, by, CLOSE_BUTTON_SIZE, CLOSE_BUTTON_SIZE};
        if (point_in_rect(x, y, r)) { *out = r; return 1; }
        if (i == 0) bx -= MAXIMIZE_BUTTON_OFFSET;
        else bx -= MINIMIZE_BUTTON_OFFSET - MAXIMIZE_BUTTON_OFFSET;
    }
    return 0;
}

// Called at most once per clock tick or mouse movement.
#include "desktop_polish.inc"

void desktop_effects_tick(uint32_t now, uint32_t x, uint32_t y) {
    polish_tick(now,x,y);
    effect_rect_t next = {0};
    int valid = find_hover(x, y, &next);
    if (valid != hover_valid || (valid && (next.x != hover_rect.x || next.y != hover_rect.y))) {
        if (hover_valid) gui_request_damage(hover_rect.x, hover_rect.y, hover_rect.w, hover_rect.h);
        hover_valid = valid; hover_rect = next;
        if (valid) gui_request_damage(next.x, next.y, next.w, next.h);
    }
    if (window_effect.active) {
        uint32_t age = now - window_effect.start;
        damage_effect(window_effect.current);
        if (age >= EFFECT_TICKS) cancel_window_effect();
        else {
            uint32_t t = age * 256 / EFFECT_TICKS;
            t = (t * t * (768 - 2 * t)) / (256 * 256); // smoothstep
            effect_rect_t a = window_effect.from, b = window_effect.to;
            window_effect.current = (effect_rect_t){effect_lerp(a.x,b.x,t), effect_lerp(a.y,b.y,t),
                effect_lerp(a.w,b.w,t), effect_lerp(a.h,b.h,t)};
            damage_effect(window_effect.current);
        }
    }
    if (menu_fading) {
        if (!taskbar.start_menu_open || now - menu_fade_start >= EFFECT_TICKS) menu_fading = 0;
        damage_start_menu();
    }
}

static void draw_window_shadow(window_t *win) {
    if (desktop_preferences.high_contrast) return;
    uint32_t x = win->x, y = win->y, w = win->width, h = win->height;
    // Three bands give a soft falloff with a small offset.
    for (uint32_t i = 0; i < 3; i++) {
        uint32_t d = i * 2, alpha = 42 - i * 13;
        gui_blend_black_rect(x + w + d, y + 3, 2, h + d, alpha);
        gui_blend_black_rect(x + 3, y + h + d, w + d, 2, alpha);
    }
}
// Window surfaces are opaque. Subtract higher windows before copying a
// lower surface, so moving or overlapping windows cannot leave old pixels.
#define COMPOSITOR_MAX_PIECES 64
static int compositor_window_rect(window_t *win, comp_rect_t *r) {
    uint32_t sw = get_screen_width(), sh = get_screen_height();
    if (!win || !win->visible || win->minimized || effect_hides_window(win) || win->x >= sw || win->y >= sh) return 0;
    r->x0 = win->x; r->y0 = win->y;
    r->x1 = win->x + (win->width < sw - win->x ? win->width : sw - win->x);
    r->y1 = win->y + (win->height < sh - win->y ? win->height : sh - win->y);
    return r->x0 < r->x1 && r->y0 < r->y1;
}

static void compositor_draw_cursor(window_t *win) {
    if (!win->focused || !win->data || timer_ticks % 10 >= 5) return;
    uint32_t col, row;
    if (win->type == WINDOW_TYPE_TERMINAL) {
        terminal_state_t *t = (terminal_state_t*)win->data;
        col = t->cursor_col; row = t->cursor_row;
    } else if (win->type == WINDOW_TYPE_EDITOR) {
        editor_state_t *e = (editor_state_t*)win->data;
        col = e->cursor_col; row = e->cursor_row;
    } else return;
    fill_rect(win->x + 1 + col * 8 + 5,
              win->y + TITLE_BAR_HEIGHT + 1 + row * 10 + 5, 2, 10, 0x00FF00);
}

static void compositor_draw_window(int index, comp_rect_t damage) {
    window_t *win = windows[index];
    comp_rect_t bounds, initial;
    if (!compositor_window_rect(win, &bounds)) return;
    set_clip_rect(damage.x0, damage.y0, damage.x1 - damage.x0, damage.y1 - damage.y0);
    draw_window_shadow(win);
    if (!comp_intersect(bounds, damage, &initial)) return;
    comp_rect_t pieces[COMPOSITOR_MAX_PIECES], next[COMPOSITOR_MAX_PIECES];
    int count = 1;
    pieces[0] = initial;
    for (int j = index + 1; j < window_count && count; j++) {
        comp_rect_t cover;
        if (!compositor_window_rect(windows[j], &cover)) continue;
        int next_count = 0;
        for (int k = 0; k < count; k++) {
            comp_rect_t split[4];
            int n = comp_subtract(pieces[k], cover, split);
            if (next_count + n > COMPOSITOR_MAX_PIECES) {
                // Bounded storage: paint the whole intersection and let the
                // higher windows cover it in the usual stacking order.
                pieces[0] = initial; count = 1;
                goto paint;
            }
            for (int m = 0; m < n; m++) next[next_count++] = split[m];
        }
        count = next_count;
        for (int k = 0; k < count; k++) pieces[k] = next[k];
    }
paint:
    for (int k = 0; k < count; k++) {
        comp_rect_t r = pieces[k];
        set_clip_rect(r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0);
        draw_window(win);
        compositor_draw_cursor(win);
    }
}

static void compose_region(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    uint32_t sw = get_screen_width(), sh = get_screen_height();
    if (x >= sw || y >= sh || !w || !h) return;
    if (w > sw - x) w = sw - x;
    if (h > sh - y) h = sh - y;
#ifdef GEMINI_COMPOSITOR_STATS
    compositor_stat_regions++;
    compositor_stat_pixels += w * h;
#endif
    comp_rect_t region = {x, y, x + w, y + h};
    set_clip_rect(x, y, w, h);
    draw_desktop();
    draw_desktop_icons();
    for (int i = 0; i < window_count; i++) compositor_draw_window(i, region);
    set_clip_rect(x, y, w, h);
    draw_polish_overlays();
    if (window_effect.active) {
        effect_rect_t r = window_effect.current;
        gui_draw_window_preview(window_effect.pixels, window_effect.sw, window_effect.sh,
                                window_effect.title, r.x, r.y, r.w, r.h);
    }
    draw_taskbar();
    if (taskbar.start_menu_open) {
        draw_start_menu();
        if (menu_fading) {
            uint32_t age = frame_clock_ticks - menu_fade_start;
            uint32_t alpha = age >= EFFECT_TICKS ? 0 : (100 * (EFFECT_TICKS - age)) / EFFECT_TICKS;
            gui_blend_black_rect(TASKBAR_SIDE_MARGIN, sh - taskbar.height - START_MENU_HEIGHT - 8,
                                 START_MENU_WIDTH, START_MENU_HEIGHT, alpha);
        }
    }
    clear_clip_rect();
    gui_present_rect(x, y, w, h);
}
void redraw_desktop() { gui_request_full_redraw(); }

// Light redraw: blit dirty/focused windows (+ taskbar when needed).
// Full redraw: restore wallpaper (close/move/minimize/etc).
void process_pending_redraw() {
#ifdef GEMINI_COMPOSITOR_STATS
    compositor_stat_frames++;
#endif
    // Capture all dirty windows before composing any region.
    for (int i = 0; i < window_count; i++) {
        window_t *win = windows[i];
        if (win->visible && !win->minimized && win->dirty) {
            damage_window(win);
            gui_prepare_window(win);
        }
    }
    if (gui_taskbar_dirty) {
        uint32_t sh = get_screen_height();
        if (sh >= taskbar.height)
            gui_request_damage(0, sh - taskbar.height, get_screen_width(), taskbar.height);
    }
    int full = gui_full_redraw;
    int count = damage_count;
    gui_damage_t regions[GUI_MAX_DAMAGE];
    for (int i = 0; i < count; i++) regions[i] = damage[i];
    gui_full_redraw = 0;
    gui_taskbar_dirty = 0;
    damage_count = 0;
    if (full) {
        compose_region(0, 0, get_screen_width(), get_screen_height());
    } else if (count) {
        for (int i = 0; i < count; i++)
            compose_region(regions[i].x, regions[i].y, regions[i].w, regions[i].h);
    } else {
        // Legacy callers without damage usually changed the focused window
        // or the taskbar. Keep their updates local as well.
        for (int i = 0; i < window_count; i++) {
            window_t *win = windows[i];
            if (win->visible && win->focused && !win->minimized) {
                win->dirty = 1;
                gui_prepare_window(win);
                compose_region(win->x, win->y, win->width, win->height);
            }
        }
        uint32_t sw = get_screen_width(), sh = get_screen_height();
        if (sh >= taskbar.height)
            compose_region(0, sh - taskbar.height, sw, taskbar.height);
        if (taskbar.start_menu_open && sh >= taskbar.height + START_MENU_HEIGHT + 8)
            compose_region(TASKBAR_SIDE_MARGIN, sh - taskbar.height - START_MENU_HEIGHT - 8,
                           START_MENU_WIDTH, START_MENU_HEIGHT);
        if (taskbar.volume_popup_open && sw >= 156 + TASKBAR_SIDE_MARGIN && sh >= taskbar.height + 152)
            compose_region(sw - 156 - TASKBAR_SIDE_MARGIN, sh - taskbar.height - 152, 156, 140);
    }
}

// Helper forward declarations
static int explorer_compare(fs_node_t *a, fs_node_t *b, int mode) {
    if (a->type != b->type) return a->type==FS_DIRECTORY ? -1 : 1;
    if (mode==1 && a->size != b->size) return a->size < b->size ? -1 : 1;
    if (mode==2) {
        int ai=0,bi=0;
        for (int i=0;a->name[i];i++) if (a->name[i]=='.') ai=i+1;
        for (int i=0;b->name[i];i++) if (b->name[i]=='.') bi=i+1;
        int j=0;
        while (a->name[ai+j] && b->name[bi+j] &&
               ascii_upper(a->name[ai+j])==ascii_upper(b->name[bi+j])) j++;
        int d=ascii_upper(a->name[ai+j])-ascii_upper(b->name[bi+j]);
        if (d) return d;
    }
    int i=0;
    while (a->name[i] && b->name[i] && ascii_upper(a->name[i])==ascii_upper(b->name[i])) i++;
    return ascii_upper(a->name[i])-ascii_upper(b->name[i]);
}
static int explorer_list(explorer_data_t *ed, fs_node_t **items, int max) {
    int n=fs_list_dir(ed->current_dir,items,max);
    for (int i=1;i<n;i++) {
        fs_node_t *v=items[i]; int j=i;
        while (j>0 && explorer_compare(v,items[j-1],ed->sort_mode)<0) {
            items[j]=items[j-1]; j--;
        }
        items[j]=v;
    }
    return n;
}
static void update_explorer_view(window_t* win);
static int handle_installer_click(window_t* win, uint32_t rel_x, uint32_t rel_y);
static void update_installer_copy(window_t* win);
void update_installers(void);
void launch_text_editor(fs_node_t* file);
void launch_bmp_viewer(fs_node_t* file);
void launch_file_explorer(fs_node_t* start_dir);
void launch_terminal();
void launch_installer();
void launch_settings();
void launch_log_viewer();
void launch_calculator();
void launch_notepad();
void launch_sound_test();
void launch_snake();
void launch_pong();
void launch_geometry_dash();
void launch_task_manager();
void launch_file_dialog(int mode);
void launch_confirm_dialog(const char* message);
void launch_properties_dialog(fs_node_t* node);
void file_dialog_input_char(window_t* win, char c);
static fs_node_t* file_dialog_selected_node(file_dialog_state_t* fd);
static void file_dialog_set_filename(file_dialog_state_t* fd, const char* name);
static void file_dialog_navigate_to(window_t* win, file_dialog_state_t* fd, fs_node_t* dir);
static void file_dialog_open_selected(window_t* win, file_dialog_state_t* fd);
static void file_dialog_save_current(window_t* win, file_dialog_state_t* fd);
static window_t* task_manager_get_selected_window(task_manager_state_t* tm);
static void task_manager_restart_selected(window_t* manager_win);
static void launch_associated_app(fs_node_t* file);
#include "app_store_ui.inc"
void snake_update_game(window_t* win);
void pong_update_game(window_t* win);
void geometry_dash_update_game(window_t* win);
const char* get_system_time();

static void bmp_viewer_on_resize(window_t* win) {
    if (!win || !win->data) return;
    bmp_viewer_state_t* vs = (bmp_viewer_state_t*)win->data;
    fs_node_t* file = vs->file;
    // The file may have been deleted or shrunk since the viewer opened.
    if (!file || !file->in_use || !file->data || file->allocated_size < 54) return;
    uint8_t* d = file->data;
    if (d[0] != 'B' || d[1] != 'M') return;

    uint32_t bfOff = (uint32_t)d[10] | ((uint32_t)d[11] << 8) | ((uint32_t)d[12] << 16) | ((uint32_t)d[13] << 24);
    int32_t w = (int32_t)d[18] | ((int32_t)d[19] << 8) | ((int32_t)d[20] << 16) | ((int32_t)d[21] << 24);
    int32_t h = (int32_t)d[22] | ((int32_t)d[23] << 8) | ((int32_t)d[24] << 16) | ((int32_t)d[25] << 24);
    uint16_t bpp = (uint16_t)d[28] | ((uint16_t)d[29] << 8);

    // Draw image info
    char info[64];
    char w_str[16], h_str[16], bpp_str[8];
    util_itoa(w, w_str, 16);
    util_itoa(h, h_str, 16);
    util_itoa(bpp, bpp_str, 8);
    
    util_strlcpy(info, "Size: ", 64);
    util_strlcat(info, w_str, 64);
    util_strlcat(info, "x", 64);
    util_strlcat(info, h_str, 64);
    util_strlcat(info, " ", 64);
    util_strlcat(info, bpp_str, 64);
    util_strlcat(info, "bpp", 64);
    
    win_fill_rect(win, 0, 0, win->allocated_width, 20, 0x404040);
    win_draw_string(win, 5, 5, info, COLOR_WHITE);
    int abs_h = (h > 0) ? h : -h;
    if (w <= 0 || abs_h <= 0) return;

    // Clear content area (below info bar)
    win_fill_rect(win, 0, 20, win->allocated_width, win->allocated_height - 20, COLOR_WHITE);

    int row_bytes = ((bpp * w + 31) / 32) * 4;
    // Full pixel-range check: offset + height*stride must stay inside the
    // loaded buffer â€” not just the header offset.
    if ((bpp != 24 && bpp != 32) || row_bytes <= 0 ||
        bfOff >= (uint32_t)file->allocated_size ||
        (uint32_t)abs_h > ((uint32_t)file->allocated_size - bfOff) / (uint32_t)row_bytes) {
        win_draw_string(win, 10, 30, "Unsupported BMP format", COLOR_RED);
        return;
    }

    uint8_t* pxbase = d + bfOff;
    for (int yy = 0; yy < abs_h; yy++) {
        int src_row = (h > 0) ? (abs_h - 1 - yy) : yy;
        uint8_t* row = pxbase + (src_row * row_bytes);
        for (int xx = 0; xx < w; xx++) {
            if (xx >= (int)win->allocated_width || (yy + 20) >= (int)win->allocated_height) break;
            uint8_t b = row[xx * (bpp/8) + 0];
            uint8_t g = row[xx * (bpp/8) + 1];
            uint8_t r = row[xx * (bpp/8) + 2];
            uint32_t color = (r << 16) | (g << 8) | b;
            win_set_pixel(win, xx, yy + 20, color);
        }
    }
}

#include "syscall_api.h"

// Write one packed pixel using the same byte layout as fill_rect().
static void write_framebuffer_pixel(uint8_t* dst_px, uint32_t bytes_per_pixel, uint32_t packed) {
    if (bytes_per_pixel == 4) {
        *(uint32_t*)dst_px = packed;
    } else if (bytes_per_pixel == 3) {
        dst_px[0] = (uint8_t)(packed & 0xFF);
        dst_px[1] = (uint8_t)((packed >> 8) & 0xFF);
        dst_px[2] = (uint8_t)((packed >> 16) & 0xFF);
    } else {
        for (uint32_t i = 0; i < bytes_per_pixel; i++) {
            dst_px[i] = (uint8_t)((packed >> (i * 8)) & 0xFF);
        }
    }
}

static uint8_t icon_pixel_is_padding(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha) {
    (void)red;
    (void)green;
    (void)blue;
    return alpha < 128;
}

// Draw a 32-bit BMP icon: binary transparency, no alpha blending (avoids 24bpp glitches).
// scale = 1 draws native size; scale = 2 doubles each source pixel (clean integer upscale).
static void draw_embedded_bmp_scaled(const uint8_t* bmp_data, uint32_t x, uint32_t y,
                                     uint32_t scale) {
    if (!bmp_data || scale == 0) return;
    if (bmp_data[0] != 'B' || bmp_data[1] != 'M') return;

    uint32_t bfOff = (uint32_t)bmp_data[10] | ((uint32_t)bmp_data[11] << 8) |
                     ((uint32_t)bmp_data[12] << 16) | ((uint32_t)bmp_data[13] << 24);
    int32_t w = (int32_t)bmp_data[18] | ((int32_t)bmp_data[19] << 8) |
               ((int32_t)bmp_data[20] << 16) | ((int32_t)bmp_data[21] << 24);
    int32_t h = (int32_t)bmp_data[22] | ((int32_t)bmp_data[23] << 8) |
               ((int32_t)bmp_data[24] << 16) | ((int32_t)bmp_data[25] << 24);
    uint16_t bpp = (uint16_t)bmp_data[28] | ((uint16_t)bmp_data[29] << 8);

    if (w <= 0 || h == 0 || bpp != 32) return;

    uint32_t abs_h = (h < 0) ? (uint32_t)(-h) : (uint32_t)h;
    // bpp is bits-per-pixel (32), not bytes â€” must match draw_bmp_wallpaper() formula.
    uint32_t row_bytes = (((uint32_t)bpp * (uint32_t)w + 31u) / 32u) * 4u;
    const uint8_t* src_base = bmp_data + bfOff;

    uint32_t screen_w = get_screen_width();
    uint32_t screen_h = get_screen_height();
    if (screen_w == 0 || screen_h == 0) return;

    uint32_t bytes_per_pixel = get_bytes_per_pixel();
    uint32_t pitch = get_pitch();
    uint8_t* framebuffer = gui_render_buffer();
    if (!framebuffer || bytes_per_pixel == 0) return;

    uint32_t out_w = (uint32_t)w * scale;
    uint32_t out_h = abs_h * scale;
    if (out_w == 0 || out_h == 0) return;

    for (uint32_t dy = 0; dy < out_h; dy++) {
        uint32_t src_dy = dy / scale;
        if (src_dy >= abs_h) continue;
        uint32_t src_y = (h > 0) ? (abs_h - 1 - src_dy) : src_dy;
        const uint8_t* src_row = src_base + (src_y * row_bytes);

        uint32_t draw_y = y + dy;
        if (draw_y >= screen_h) continue;
        uint8_t* dst_row = framebuffer + (draw_y * pitch);

        for (uint32_t dx = 0; dx < out_w; dx++) {
            uint32_t src_dx = dx / scale;
            if (src_dx >= (uint32_t)w) continue;

            uint32_t draw_x = x + dx;
            if (draw_x >= screen_w) continue;
            if (!gui_point_visible(draw_x, draw_y)) continue;

            const uint8_t* src_px = src_row + (src_dx * 4);
            uint8_t blue = src_px[0];
            uint8_t green = src_px[1];
            uint8_t red = src_px[2];
            uint8_t alpha = src_px[3];

            if (icon_pixel_is_padding(red, green, blue, alpha)) continue;

            uint32_t color = ((uint32_t)red << 16) | ((uint32_t)green << 8) | (uint32_t)blue;
            uint32_t packed = vbe_pack_color(color);
            write_framebuffer_pixel(dst_row + (draw_x * bytes_per_pixel), bytes_per_pixel, packed);
        }
    }
}

static void draw_embedded_bmp(const uint8_t* bmp_data, uint32_t x, uint32_t y) {
    draw_embedded_bmp_scaled(bmp_data, x, y, 1);
}

// Draw BMP scaled to a square output size (taskbar tabs, etc.).
static void draw_embedded_bmp_fitted(const uint8_t* bmp_data, uint32_t x, uint32_t y,
                                     uint32_t out_size) {
    if (!bmp_data || out_size == 0) return;
    if (bmp_data[0] != 'B' || bmp_data[1] != 'M') return;

    uint32_t bfOff = (uint32_t)bmp_data[10] | ((uint32_t)bmp_data[11] << 8) |
                     ((uint32_t)bmp_data[12] << 16) | ((uint32_t)bmp_data[13] << 24);
    int32_t w = (int32_t)bmp_data[18] | ((int32_t)bmp_data[19] << 8) |
               ((int32_t)bmp_data[20] << 16) | ((int32_t)bmp_data[21] << 24);
    int32_t h = (int32_t)bmp_data[22] | ((int32_t)bmp_data[23] << 8) |
               ((int32_t)bmp_data[24] << 16) | ((int32_t)bmp_data[25] << 24);
    uint16_t bpp = (uint16_t)bmp_data[28] | ((uint16_t)bmp_data[29] << 8);

    if (w <= 0 || h == 0 || bpp != 32) return;

    uint32_t abs_h = (h < 0) ? (uint32_t)(-h) : (uint32_t)h;
    uint32_t row_bytes = (((uint32_t)bpp * (uint32_t)w + 31u) / 32u) * 4u;
    const uint8_t* src_base = bmp_data + bfOff;

    uint32_t screen_w = get_screen_width();
    uint32_t screen_h = get_screen_height();
    if (screen_w == 0 || screen_h == 0) return;

    uint32_t bytes_per_pixel = get_bytes_per_pixel();
    uint32_t pitch = get_pitch();
    uint8_t* framebuffer = gui_render_buffer();
    if (!framebuffer || bytes_per_pixel == 0) return;

    for (uint32_t dy = 0; dy < out_size; dy++) {
        uint32_t src_dy = (dy * abs_h) / out_size;
        if (src_dy >= abs_h) continue;
        uint32_t src_y = (h > 0) ? (abs_h - 1 - src_dy) : src_dy;
        const uint8_t* src_row = src_base + (src_y * row_bytes);

        uint32_t draw_y = y + dy;
        if (draw_y >= screen_h) continue;
        uint8_t* dst_row = framebuffer + (draw_y * pitch);

        for (uint32_t dx = 0; dx < out_size; dx++) {
            uint32_t src_dx = (dx * (uint32_t)w) / out_size;
            if (src_dx >= (uint32_t)w) continue;

            uint32_t draw_x = x + dx;
            if (draw_x >= screen_w) continue;
            if (!gui_point_visible(draw_x, draw_y)) continue;

            const uint8_t* src_px = src_row + (src_dx * 4);
            uint8_t blue = src_px[0];
            uint8_t green = src_px[1];
            uint8_t red = src_px[2];
            uint8_t alpha = src_px[3];

            if (icon_pixel_is_padding(red, green, blue, alpha)) continue;

            uint32_t color = ((uint32_t)red << 16) | ((uint32_t)green << 8) | (uint32_t)blue;
            uint32_t packed = vbe_pack_color(color);
            write_framebuffer_pixel(dst_row + (draw_x * bytes_per_pixel), bytes_per_pixel, packed);
        }
    }
}

static const uint8_t* window_type_icon_bitmap(uint8_t type) {
    switch (type) {
#ifdef ICON_HAS_FILESYSTEM
        case WINDOW_TYPE_EXPLORER:
            return filesystem_icon_data;
#endif
#ifdef ICON_HAS_TEXTEDITOR
        case WINDOW_TYPE_EDITOR:
        case WINDOW_TYPE_LOG_VIEWER:
            return texteditor_icon_data;
#endif
#ifdef ICON_HAS_NOTEPAD
        case WINDOW_TYPE_NOTEPAD:
            return notepad_icon_data;
#endif
#ifdef ICON_HAS_CALCULATOR
        case WINDOW_TYPE_CALCULATOR:
            return calculator_icon_data;
#endif
#ifdef ICON_HAS_INSTALLER
        case WINDOW_TYPE_INSTALLER:
            return installer_icon_data;
#endif
#ifdef ICON_HAS_SOUND
        case WINDOW_TYPE_SOUND_TEST:
            return sound_icon_data;
#endif
#ifdef ICON_HAS_SNAKE
        case WINDOW_TYPE_SNAKE:
            return snake_icon_data;
#endif
#ifdef ICON_HAS_PONG
        case WINDOW_TYPE_PONG:
            return pong_icon_data;
#endif
#ifdef ICON_HAS_GEOMETRY_DASH
        case WINDOW_TYPE_GEOMETRY_DASH:
            return geometry_dash_icon_data;
#endif
#ifdef ICON_HAS_SETTINGS
        case WINDOW_TYPE_SETTINGS:
            return settings_icon_data;
#endif
#ifdef ICON_HAS_TASK_MANAGER
        case WINDOW_TYPE_TASK_MANAGER:
            return task_manager_icon_data;
#endif
        default:
            break;
    }
    return NULL;
}

static void draw_taskbar_icon_fallback(uint8_t type, uint32_t x, uint32_t y, uint32_t size) {
    uint32_t cy = y + size / 2;

    switch (type) {
        case WINDOW_TYPE_SOUND_TEST:
            fill_rect(x + 4, cy - 4, 3, 8, COLOR_WHITE);
            fill_rect(x + 7, cy - 2, 2, 4, COLOR_WHITE);
            fill_rect(x + 9, cy - 6, 2, 2, COLOR_WHITE);
            fill_rect(x + 11, cy - 8, 2, 2, COLOR_WHITE);
            break;
        case WINDOW_TYPE_APP_STORE:
            draw_string(x + 5, y + 8, "AS", COLOR_WHITE);
            break;
        case WINDOW_TYPE_TERMINAL:
            draw_string(x + 3, y + 8, ">_", 0x2ED573);
            break;
        case WINDOW_TYPE_SNAKE:
            draw_string(x + 6, y + 8, "SN", 0x9BE7A8);
            break;
        case WINDOW_TYPE_PONG:
            draw_string(x + 6, y + 8, "PG", 0x9BE7A8);
            break;
        case WINDOW_TYPE_GEOMETRY_DASH:
            draw_string(x + 4, y + 8, "GD", 0x9BE7A8);
            break;
        case WINDOW_TYPE_TASK_MANAGER:
            draw_string(x + 4, y + 8, "TM", COLOR_WHITE);
            break;
        case WINDOW_TYPE_SETTINGS:
            draw_string(x + 4, y + 8, "SET", COLOR_WHITE);
            break;
        default:
            fill_rect(x + 4, y + 4, size - 8, size - 8, 0x4A4F5C);
            draw_rect(x + 4, y + 4, size - 8, size - 8, COLOR_WHITE);
            break;
    }
}

static const uint8_t* desktop_icon_bitmap(int index) {
    switch (index) {
#ifdef ICON_HAS_FILESYSTEM
        case 0: return filesystem_icon_data;
#endif
#ifdef ICON_HAS_TEXTEDITOR
        case 1: return texteditor_icon_data;
#endif
#ifdef ICON_HAS_CALCULATOR
        case 2: return calculator_icon_data;
#endif
#ifdef ICON_HAS_INSTALLER
        case 3: return installer_icon_data;
#endif
        default: break;
    }
    return NULL;
}

void draw_desktop_icon(int index) {
    if (index < 0 || index >= DESKTOP_ICON_COUNT) return;
    uint32_t ix = icons[index].x;
    uint32_t iy = icons[index].y;
    uint32_t cell_h = DESKTOP_ICON_SIZE + 24;

    // Wallpaper is already restored by the compositor.

    if (icons[index].selected) {
        fill_rect(ix, iy, DESKTOP_GRID_SIZE - 8, DESKTOP_ICON_SIZE + 18, 0x3366FF);
    }
    
    if (index == DESKTOP_STUDIO_ICON) {
        // Editor window with a title bar and code prompt.
        uint32_t x = ix + 17, y = iy + 10;
        fill_rect(x, y, 78, 58, 0x10253A);
        fill_rect(x + 2, y + 2, 74, 12, 0x3178C6);
        fill_rect(x + 7, y + 6, 4, 4, 0xFFFFFF);
        fill_rect(x + 15, y + 6, 4, 4, 0xA9D5FF);
        draw_ui_string(x + 13, y + 25, "< / >", 0x77E5C4, 56);
        fill_rect(x + 13, y + 45, 31, 2, 0x6DA8DF);
    }
    const uint8_t* icon_data = desktop_icon_bitmap(index);

    if (icon_data) {
        int32_t bmp_w = (int32_t)icon_data[18] | ((int32_t)icon_data[19] << 8) |
                        ((int32_t)icon_data[20] << 16) | ((int32_t)icon_data[21] << 24);
        int32_t bmp_h = (int32_t)icon_data[22] | ((int32_t)icon_data[23] << 8) |
                        ((int32_t)icon_data[24] << 16) | ((int32_t)icon_data[25] << 24);
        uint32_t src_h = (bmp_h < 0) ? (uint32_t)(-bmp_h) : (uint32_t)bmp_h;
        if (bmp_w <= 0 || src_h == 0) return;

        uint32_t drawn_w = (uint32_t)bmp_w;
        uint32_t icon_x = ix + (DESKTOP_GRID_SIZE > drawn_w ? (DESKTOP_GRID_SIZE - drawn_w) / 2 : 0);
        draw_embedded_bmp_scaled(icon_data, icon_x, iy, 1);
    }
    
    // Center label under the icon
    uint32_t name_len = 0;
    while (icons[index].name[name_len] && name_len < 31) name_len++;
    uint32_t max_chars = (DESKTOP_GRID_SIZE - 8) / 8;
    if (name_len > max_chars) name_len = max_chars;
    uint32_t text_w = name_len * 8;
    uint32_t text_x = ix + (DESKTOP_GRID_SIZE - text_w) / 2;
    fill_rect(text_x - 3, iy + DESKTOP_ICON_SIZE + 5, text_w + 6, 18,
              icons[index].selected ? 0x3366FF : 0x252B38);
    draw_ui_string(text_x, iy + DESKTOP_ICON_SIZE + 7, icons[index].name, COLOR_WHITE, text_w);
}

void draw_desktop_icons() { for (int i = 0; i < DESKTOP_ICON_COUNT; i++) draw_desktop_icon(i); }

void draw_taskbar() {
    uint32_t screen_w = get_screen_width();
    uint32_t screen_h = get_screen_height();

    uint32_t bar_x = TASKBAR_SIDE_MARGIN;
    uint32_t bar_y = screen_h - taskbar.height + TASKBAR_BOTTOM_INSET;
    uint32_t bar_w = screen_w - (TASKBAR_SIDE_MARGIN * 2);
    uint32_t bar_h = taskbar.height - (TASKBAR_BOTTOM_INSET * 2);
    uint32_t bar_radius = min_u32(TASKBAR_CORNER_RADIUS, min_u32(bar_w / 2, bar_h / 2));

    // Floating rounded taskbar with a darker, softer pill-like look.
    fill_rounded_rect(bar_x + 2, bar_y + 3, bar_w, bar_h, bar_radius, 0x06080C);
    draw_rounded_rect(bar_x, bar_y, bar_w, bar_h, bar_radius, desktop_preferences.high_contrast ? 0x000000 : 0x171A22, desktop_preferences.high_contrast ? 0xFFFF00 : 0x2F3642);
    fill_rect(bar_x + 8, bar_y + 4, bar_w - 16, 2, 0x313743);
    fill_rect(bar_x + bar_radius, bar_y + 1, bar_w - (bar_radius * 2), 1, 0x49515D);

    uint32_t start_x = taskbar.start_button_x;
    uint32_t start_y = taskbar.start_button_y;
    uint32_t start_w = taskbar.start_button_width;
    uint32_t start_h = taskbar.start_button_height;
    uint32_t start_radius = min_u32(14, min_u32(start_w / 2, start_h / 2));
    draw_rounded_rect(start_x, start_y, start_w, start_h, start_radius,
                      desktop_hover_matches(start_x, start_y) ? 0x48E58A : 0x2ED573, 0x177A3E);
    draw_ui_string(start_x + 10, start_y + 11, "START", COLOR_WHITE, 54);

    uint32_t tab_w = TASKBAR_TAB_WIDTH;
    uint32_t tab_x = start_x + start_w + 38;
    uint32_t tab_h = start_h - 8;
    uint32_t tab_y = start_y + 4;
    uint32_t tray_w = 138;
    uint32_t taskbar_icon_size = TASKBAR_TAB_ICON_SIZE;
    uint32_t taskbar_icon_pad = TASKBAR_TAB_PAD;

    for (int i = 0; i < window_count; i++) {
        if (!windows[i]->visible && !windows[i]->minimized) continue;

        uint32_t tab_color;
        uint32_t border_color;
        if (windows[i]->focused) {
            tab_color = desktop_accent();
            border_color = 0x67A9FF;
        } else if (windows[i]->minimized) {
            tab_color = 0x23262C;
            border_color = 0x454B57;
        } else {
            tab_color = 0x2B2E36;
            border_color = 0x4A4F5C;
        }

        if (tab_x + tab_w > screen_w - tray_w - TASKBAR_SIDE_MARGIN) break;

        if (desktop_hover_matches(tab_x, tab_y) && !windows[i]->focused) {
            tab_color = 0x394658; border_color = 0x657992;
        }
        draw_rounded_rect(tab_x, tab_y, tab_w, tab_h, min_u32(10, tab_h / 2), tab_color, border_color);

        uint32_t icon_x = tab_x + taskbar_icon_pad;
        uint32_t icon_y = tab_y + (tab_h > taskbar_icon_size ? (tab_h - taskbar_icon_size) / 2 : 0);
        const uint8_t* tab_icon = window_type_icon_bitmap(windows[i]->type);
        if (tab_icon) {
            draw_embedded_bmp_fitted(tab_icon, icon_x, icon_y, taskbar_icon_size);
        } else {
            draw_taskbar_icon_fallback(windows[i]->type, icon_x, icon_y, taskbar_icon_size);
        }

        if (windows[i]->focused) fill_rect(tab_x+6,tab_y+tab_h-3,tab_w-12,2,0xFFFFFF);
        if (windows[i]->minimized) {
            fill_rect(icon_x, icon_y + taskbar_icon_size - 3, taskbar_icon_size, 2, 0x9BE7A8);
        }

        tab_x += tab_w + 8;
    }

    uint32_t tray_x = screen_w - tray_w - TASKBAR_SIDE_MARGIN;
    uint32_t tray_y = start_y + 4;
    taskbar.clock_x = tray_x;
    taskbar.clock_y = tray_y;
    draw_rounded_rect(tray_x, tray_y, tray_w, start_h - 8, min_u32(12, (start_h - 8) / 2), 0x23262C, 0x4A4F5C);

    uint32_t vol_icon_x = tray_x + 8;
    uint32_t vol_icon_y = tray_y + 6;
    fill_rect(vol_icon_x, vol_icon_y + 6, 3, 8, COLOR_WHITE);
    fill_rect(vol_icon_x + 3, vol_icon_y + 8, 2, 4, COLOR_WHITE);
    fill_rect(vol_icon_x + 5, vol_icon_y + 4, 2, 2, COLOR_WHITE);
    fill_rect(vol_icon_x + 7, vol_icon_y + 2, 2, 2, COLOR_WHITE);

    draw_ui_string(tray_x + 22, tray_y + 9, get_system_time(), COLOR_WHITE, 110);

    uint32_t shell_x = start_x + start_w + 2;
    uint32_t shell_y = start_y + 7;
    draw_rounded_rect(shell_x, shell_y, 28, 26, 10, 0x111318, 0x2ED573);
    draw_string(shell_x + 6, shell_y + 9, ">_", 0x2ED573);

    if (taskbar.volume_popup_open) {
        uint32_t popup_w = 156;
        uint32_t popup_h = 140;
        uint32_t popup_x = screen_w - popup_w - TASKBAR_SIDE_MARGIN;
        uint32_t popup_y = screen_h - taskbar.height - popup_h - 12;

        draw_rounded_rect(popup_x, popup_y, popup_w, popup_h, 14, 0xF4F4F2, COLOR_BLACK);
        draw_string(popup_x + 12, popup_y + 10, "Volume", COLOR_BLACK);

        fill_rect(popup_x + 20, popup_y + 46, 116, 18, 0xFFFFFF);
        draw_rect(popup_x + 20, popup_y + 46, 116, 18, COLOR_BLACK);

        uint32_t vol = 50;
        uint32_t fill_width = (vol * 116) / 100;
        if (fill_width > 2) {
            fill_rect(popup_x + 21, popup_y + 47, fill_width - 2, 16, 0x2F80ED);
        }

        draw_rounded_rect(popup_x + 20, popup_y + 84, 116, 28, 10, 0xD7D7D7, COLOR_BLACK);
        draw_string(popup_x + 56, popup_y + 94, "Mute", COLOR_BLACK);
    }
}

void draw_start_menu() {
    if (!taskbar.start_menu_open) return;
    uint32_t x=TASKBAR_SIDE_MARGIN, y=get_screen_height()-taskbar.height-START_MENU_HEIGHT-8;
    fill_rect(x,y,START_MENU_WIDTH,START_MENU_HEIGHT,0xDDDDDD);
    draw_rect(x,y,START_MENU_WIDTH,START_MENU_HEIGHT,desktop_preferences.high_contrast ? 0xFFFF00 : 0x222222);
    fill_rect(x+6,y+5,START_MENU_WIDTH-12,26,0xFFFFFF);
    draw_rect(x+6,y+5,START_MENU_WIDTH-12,26,desktop_accent());
    draw_ui_string(x+12,y+11,start_query[0] ? start_query : "Search applications",0x222222,START_MENU_WIDTH-24);
    for (int row=0;row<8;row++) {
        int item=start_item_at(row+taskbar.start_menu_scroll);
        if (item<0) break;
        uint32_t ry=y+36+row*32;
        if (desktop_hover_matches(x+6,ry) || (start_keyboard_selected && row==0))
            fill_rounded_rect(x+6,ry,START_MENU_WIDTH-12,28,4,0xB8CBE5);
        char name[32];
        draw_ui_string(x+14,ry+6,start_item_label(item,name,sizeof(name)),(item==13 || item==14) ? 0x992222 : 0x111111,START_MENU_WIDTH-28);
    }
}

static void damage_start_menu(void) {
    uint32_t sh = get_screen_height();
    if (sh >= taskbar.height + START_MENU_HEIGHT + 8)
        gui_request_damage(TASKBAR_SIDE_MARGIN, sh - taskbar.height - START_MENU_HEIGHT - 8,
                           START_MENU_WIDTH, START_MENU_HEIGHT);
    gui_request_taskbar_redraw();
}
void clear_start_menu() {
    taskbar.start_menu_open = 0;
    damage_start_menu();
}

static int explorer_hit(window_t *win, explorer_data_t *ed, uint32_t x, uint32_t y) {
    fs_node_t *items[FS_MAX_CHILDREN]; int n=explorer_list(ed,items,FS_MAX_CHILDREN);
    if (ed->view_mode) {
        if (y<75) return -1;
        int i=ed->scroll+(y-75)/22;
        return i<n ? i : -1;
    }
    if (y<50 || x<20) return -1;
    unsigned col=(x-20)/EXPLORER_GRID_W;
    if (col>=4) return -1;
    int i=ed->scroll*4+(int)((y-50)/EXPLORER_GRID_H)*4+col;
    return i<n ? i : -1;
}
static int explorer_context(uint32_t x,uint32_t y) {
    window_t *w=find_window_at(x,y);
    if (!w || w->type!=WINDOW_TYPE_EXPLORER || !w->data ||
        x<=w->x || y<=w->y+TITLE_BAR_HEIGHT) return 0;
    explorer_data_t *ed=w->data;
    uint32_t rx=x-w->x-1, ry=y-w->y-TITLE_BAR_HEIGHT-1;
    int i=explorer_hit(w,ed,rx,ry);
    fs_node_t *items[FS_MAX_CHILDREN]; int n=explorer_list(ed,items,FS_MAX_CHILDREN);
    if (i<0 || i>=n || w->allocated_width<134 || w->allocated_height<68) return 0;
    bring_to_front(w); ed->selected_node=items[i]; ed->context_open=1;
    ed->context_x=rx < w->allocated_width-134 ? rx : w->allocated_width-134;
    ed->context_y=ry < w->allocated_height-68 ? ry : w->allocated_height-68;
    update_explorer_view(w); gui_request_window_redraw(w); return 1;
}
int desktop_explorer_context(void) {
    window_t *w=get_focused_window();
    if (!w || w->type!=WINDOW_TYPE_EXPLORER || !w->data ||
        w->allocated_width<146 || w->allocated_height<124) return 0;
    explorer_data_t *ed=w->data;
    if (!ed->selected_node || !fs_node_valid(ed->selected_node)) {
        fs_node_t *items[FS_MAX_CHILDREN];
        if (explorer_list(ed,items,FS_MAX_CHILDREN)<=0) return 0;
        ed->selected_node=items[0];
    }
    ed->context_open=1; ed->context_x=12; ed->context_y=50;
    update_explorer_view(w); gui_request_window_redraw(w);
    return 1;
}

int handle_mouse_click(uint32_t x, uint32_t y, uint8_t button) {
    if (button == MOUSE_LEFT && polish_click(x,y)) return 1;
    if (button == MOUSE_RIGHT) return explorer_context(x,y);
    if (button != MOUSE_LEFT) return 0;
    uint32_t screen_w = get_screen_width();
    uint32_t screen_h = get_screen_height();

    if (!gui_redraw_active()) cancel_window_effect();
    uint32_t menu_y = screen_h >= taskbar.height + START_MENU_HEIGHT + 8 ?
        screen_h - taskbar.height - START_MENU_HEIGHT - 8 : 0;
    int over_overlay = y >= screen_h - taskbar.height ||
        (taskbar.start_menu_open && x >= TASKBAR_SIDE_MARGIN &&
         x < TASKBAR_SIDE_MARGIN + START_MENU_WIDTH && y >= menu_y && y < menu_y + START_MENU_HEIGHT);
    window_t* win = over_overlay ? 0 : find_window_at(x, y);
    if (win) {
        bring_to_front(win);
        gui_request_window_redraw(win);
        win = windows[window_count - 1];
        
        uint32_t btn_x = win->x + win->width - CLOSE_BUTTON_SIZE - CLOSE_BUTTON_MARGIN - 1;
        uint32_t btn_y = win->y + CLOSE_BUTTON_MARGIN + 1;
        
        // Close
        if (x >= btn_x && x < btn_x + CLOSE_BUTTON_SIZE && y >= btn_y && y < btn_y + CLOSE_BUTTON_SIZE) {
            void destroy_window(window_t*); destroy_window(win);
            return 1;
        }
        // Maximize
        btn_x -= MAXIMIZE_BUTTON_OFFSET;
        if (x >= btn_x && x < btn_x + CLOSE_BUTTON_SIZE && y >= btn_y && y < btn_y + CLOSE_BUTTON_SIZE) {
            animate_maximize(win);
            damage_window(win);
            if (win->maximized) {
                win->x = win->old_x; win->y = win->old_y; win->width = win->old_width; win->height = win->old_height;
                win->maximized = 0;
            } else {
                win->old_x = win->x; win->old_y = win->y; win->old_width = win->width; win->old_height = win->height;
                win->x = 0; win->y = 0; win->width = screen_w; win->height = screen_h - taskbar.height;
                win->maximized = 1;
            }
            void reallocate_window_buffer(window_t*, uint32_t, uint32_t);
            reallocate_window_buffer(win, win->width, win->height);
            // Let the window re-render itself if it provides a resize callback
            if (win->on_resize) win->on_resize(win);
            else if (win->type == WINDOW_TYPE_EXPLORER) update_explorer_view(win);
            damage_window(win);
            gui_request_taskbar_redraw();
            return 1;
        }
        // Minimize
        btn_x -= (MINIMIZE_BUTTON_OFFSET - MAXIMIZE_BUTTON_OFFSET);
        if (x >= btn_x && x < btn_x + CLOSE_BUTTON_SIZE && y >= btn_y && y < btn_y + CLOSE_BUTTON_SIZE) {
            start_window_effect(win, window_rect(win), tab_rect(win));
            damage_window(win);
            win->visible = 0; win->minimized = 1; win->focused = 0;
            gui_refocus_topmost(win);   // keep keystrokes landing somewhere
            gui_request_taskbar_redraw();
            return 1;
        }

        // Check for window resizing (edges and corners)
        uint32_t edge_threshold = 8;
        uint32_t win_right = win->x + win->width;
        uint32_t win_bottom = win->y + win->height;
        int is_on_right_edge = (x >= win_right - edge_threshold && x < win_right + 2);
        int is_on_left_edge = (x >= win->x - 2 && x < win->x + edge_threshold);
        int is_on_bottom_edge = (y >= win_bottom - edge_threshold && y < win_bottom + 2);
        int is_on_top_edge = (y >= win->y - 2 && y < win->y + edge_threshold);
        
        // Don't resize if clicking on title bar (unless on top edge)
        if (!is_on_top_edge || y >= win->y + TITLE_BAR_HEIGHT) {
            if (is_on_right_edge && is_on_bottom_edge) {
                resizing_window = win;
                resize_edge = 3; // bottom-right
                resize_start_x = x;
                resize_start_y = y;
                resize_start_width = win->width;
                resize_start_height = win->height;
                return 1;
            } else if (is_on_right_edge) {
                resizing_window = win;
                resize_edge = 1; // right
                resize_start_x = x;
                resize_start_width = win->width;
                return 1;
            } else if (is_on_bottom_edge) {
                resizing_window = win;
                resize_edge = 2; // bottom
                resize_start_y = y;
                resize_start_height = win->height;
                return 1;
            } else if (is_on_left_edge) {
                resizing_window = win;
                resize_edge = 4; // left
                resize_start_x = x;
                resize_start_width = win->width;
                return 1;
            } else if (is_on_top_edge && y < win->y + TITLE_BAR_HEIGHT) {
                resizing_window = win;
                resize_edge = 5; // top
                resize_start_y = y;
                resize_start_height = win->height;
                return 1;
            }
        }

        if (y < win->y + TITLE_BAR_HEIGHT) {
            // Check for double-click on title bar to toggle maximize/restore
            if (!window_alive(last_clicked_window)) last_clicked_window = 0;
            uint32_t current_tick = timer_ticks;
            uint32_t double_click_threshold = 20; // ticks
            uint32_t position_threshold = 10; // pixels
            
            int32_t ddx = (int32_t)x - (int32_t)last_click_x;
            int32_t ddy = (int32_t)y - (int32_t)last_click_y;
            if (ddx < 0) ddx = -ddx;
            if (ddy < 0) ddy = -ddy;
            int is_double_click = (last_clicked_window == win &&
                                  (current_tick - last_click_tick) < double_click_threshold &&
                                  ddx < position_threshold &&
                                  ddy < position_threshold);
            
            // Update last click state
            last_clicked_window = win;
            last_click_tick = current_tick;
            last_click_x = x;
            last_click_y = y;
            
            if (is_double_click) {
                animate_maximize(win);
                damage_window(win);
                // Toggle maximize/restore
                if (win->maximized) {
                    win->x = win->old_x; win->y = win->old_y; win->width = win->old_width; win->height = win->old_height;
                    win->maximized = 0;
                } else {
                    win->old_x = win->x; win->old_y = win->y; win->old_width = win->width; win->old_height = win->height;
                    uint32_t screen_w = get_screen_width();
                    uint32_t screen_h = get_screen_height();
                    win->x = 0; win->y = 0; win->width = screen_w; win->height = screen_h - taskbar.height;
                    win->maximized = 1;
                }
                void reallocate_window_buffer(window_t*, uint32_t, uint32_t);
                reallocate_window_buffer(win, win->width, win->height);
                if (win->on_resize) win->on_resize(win);
                else if (win->type == WINDOW_TYPE_EXPLORER) update_explorer_view(win);
                extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                return 1;
            }
            
            dragging_window = win;
            drag_offset_x = (int32_t)x - (int32_t)win->x;
            drag_offset_y = (int32_t)y - (int32_t)win->y;
        } else if (win->owner_pid) {
            // Content-area press on a ring-3 app window -> event queue.
            // Push DOWN + CLICK (compat) and start a content drag so the app
            // receives MOVE/UP edges for select-drag operations.
            int32_t rel_x = (int32_t)x - (int32_t)win->x - 1;
            int32_t rel_y = (int32_t)y - (int32_t)win->y - TITLE_BAR_HEIGHT - 1;
            uint32_t tick = timer_ticks;
            int32_t ddx = rel_x - app_last_x, ddy = rel_y - app_last_y;
            if (ddx < 0) ddx = -ddx;
            if (ddy < 0) ddy = -ddy;
            int is_dbl = (app_last_win == win && (tick - app_last_tick) < 20 &&
                          ddx < 10 && ddy < 10);
            app_last_win = win; app_last_tick = tick;
            app_last_x = rel_x; app_last_y = rel_y;
            gui_push_event(win, APP_EVT_MOUSE_DOWN, (uint32_t)rel_x,
                           (uint32_t)rel_y, button);
            gui_push_event(win, APP_EVT_MOUSE_CLICK, (uint32_t)rel_x,
                           (uint32_t)rel_y, button);
            if (is_dbl)
                gui_push_event(win, APP_EVT_MOUSE_DBLCLK, (uint32_t)rel_x,
                               (uint32_t)rel_y, button);
            app_drag_window = win;
            app_drag_button = button;
            extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
            return 1;
        } else if (win->type == WINDOW_TYPE_EDITOR) {
            uint32_t rel_x = x - win->x - 1; uint32_t rel_y = y - win->y - TITLE_BAR_HEIGHT - 1;
            uint32_t btn_x = win->allocated_width - 70; uint32_t btn_y = 2;
            if (rel_x >= btn_x && rel_x < btn_x + 60 && rel_y >= btn_y && rel_y < btn_y + 16) {
                editor_state_t* s = (editor_state_t*)win->data;
                if (s && s->file) {
                    int len = s->buffer_len;
                    uint32_t max = s->file->allocated_size;
                    if ((uint32_t)len > max) len = (int)max;
                    for (int k = 0; k < len; k++) s->file->data[k] = s->buffer[k];
                    s->file->size = len;
                    fs_mark_dirty(s->file);
                    fs_sync();
                    win_fill_rect(win, btn_x, btn_y, 60, 16, 0x55AA55);
                    win_draw_string(win, btn_x + 4, btn_y + 2, "SAVED", COLOR_WHITE);
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                }
                return 1;
            }
        } else if (win->type == WINDOW_TYPE_EXPLORER) {
            uint32_t rel_x = x - win->x - 1; uint32_t rel_y = y - win->y - TITLE_BAR_HEIGHT - 1;
            explorer_data_t* ed = (explorer_data_t*)win->data;
            
            if (ed->context_open) {
                uint32_t cx=ed->context_x, cy=ed->context_y;
                ed->context_open=0;
                if (rel_x>=cx && rel_x<cx+132 && rel_y>=cy && rel_y<cy+66 && ed->selected_node && fs_node_valid(ed->selected_node)) {
                    fs_node_t *node=ed->selected_node;
                    if (rel_y<cy+22) {
                        if (node->type==FS_DIRECTORY) { ed->current_dir=node; ed->scroll=0; ed->selected_node=0; }
                        else launch_associated_app(node);
                    } else if (rel_y<cy+44) launch_properties_dialog(node);
                    else {
                        launch_delete_confirmation(node, "Delete selected item?");
                    }
                    update_explorer_view(win); return 1;
                }
                update_explorer_view(win);
            }
            if (rel_y<25 && rel_x<win->allocated_width-40 && ed->current_dir) {
                fs_node_t *parts[16]; int n=0;
                for (fs_node_t *p=ed->current_dir;p && n<16;p=p->parent>=0 ? fs_get_node(p->parent) : 0)
                    parts[n++]=p;
                uint32_t bx=5;
                for (int i=n-1;i>=0;i--) {
                    const char *name=parts[i]->parent<0 ? "Root" : parts[i]->name;
                    uint32_t len=0; while (name[len] && len<20) len++;
                    if (bx+len*8+12>=win->allocated_width-42) break;
                    if (rel_x>=bx && rel_x<bx+len*8+4) {
                        ed->current_dir=parts[i]; ed->selected_node=0; ed->scroll=0;
                        update_explorer_view(win); return 1;
                    }
                    bx+=len*8+4+(i ? 12 : 0);
                }
                return 1;
            }
            if (rel_y>=28 && rel_y<46 && rel_x>=190 && rel_x<246) {
                ed->sort_mode=(ed->sort_mode+1)%3; ed->scroll=0;
                update_explorer_view(win); return 1;
            }
            // View toggle button
            uint32_t view_btn_x = win->allocated_width - 40;
            if (rel_x >= view_btn_x && rel_x < view_btn_x + 35 && rel_y >= 2 && rel_y < 22) {
                ed->view_mode = !ed->view_mode;
                ed->scroll = 0;
                update_explorer_view(win);
                extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                return 1;
            }

            // Check file operation buttons
            uint32_t op_btn_w = 40; uint32_t op_btn_h = 18; uint32_t op_spacing = 5; uint32_t op_y = 28;
            if (rel_y >= op_y && rel_y < op_y + op_btn_h) {
                if (rel_x >= 5 && rel_x < 5 + op_btn_w) {
                    if (ed->selected_node) {
                        fs_copy(ed->selected_node, ed->current_dir, ed->selected_node->name);
                        fs_sync(); ed->selected_node = 0; update_explorer_view(win);
                        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    }
                    return 1;
                } else if (rel_x >= 5 + op_btn_w + op_spacing && rel_x < 5 + (op_btn_w + op_spacing) * 2) {
                    if (ed->selected_node) {
                        fs_move(ed->selected_node, ed->current_dir, ed->selected_node->name);
                        fs_sync(); ed->selected_node = 0; update_explorer_view(win);
                        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    }
                    return 1;
                } else if (rel_x >= 5 + (op_btn_w + op_spacing) * 2 && rel_x < 5 + (op_btn_w + op_spacing) * 3) {
                    if (ed->selected_node) {
                        // Show confirmation dialog before deleting
                        char confirm_msg[128];
                        util_strlcpy(confirm_msg, "Delete ", sizeof(confirm_msg));
                        util_strlcat(confirm_msg, ed->selected_node->name, sizeof(confirm_msg));
                        util_strlcat(confirm_msg, "?", sizeof(confirm_msg));
                        launch_delete_confirmation(ed->selected_node, confirm_msg);
                    }
                    return 1;
                } else if (rel_x >= 5 + (op_btn_w + op_spacing) * 3 && rel_x < 5 + (op_btn_w + op_spacing) * 4) {
                    if (ed->selected_node) {
                        launch_properties_dialog(ed->selected_node);
                    }
                    return 1;
                }
            }

            fs_node_t* children[FS_MAX_CHILDREN];
            int count = explorer_list(ed, children, FS_MAX_CHILDREN);

            if (ed->view_mode == 1) { // List mode
                uint32_t row_y = 50 + 25;
                if (rel_y >= row_y) {
                    int i = ed->scroll + (rel_y - row_y) / 22;
                    if (i >= 0 && i < count) {
                        static uint32_t last_click_time = 0; static fs_node_t* last_clicked = 0;
                        uint32_t current_time = timer_ticks;
                        if (last_clicked == children[i] && (current_time - last_click_time) < 30) {
                            if (children[i]->type == FS_DIRECTORY) { ed->current_dir = children[i]; ed->selected_node = 0; ed->scroll = 0; }
                            else { launch_associated_app(children[i]); }
                        } else { ed->selected_node = children[i]; }
                        dragging_file_source = win;
                        dragging_file_node = children[i];
                        last_clicked = children[i]; last_click_time = current_time;
                        update_explorer_view(win);
                        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                        return 1;
                    }
                }
            } else { // Icon mode
                int start_i = ed->scroll * 4;
                for (int i = start_i; i < count; i++) {
                    uint32_t ix = 20 + ((i - start_i)%4)*EXPLORER_GRID_W;
                    uint32_t iy = 50 + ((i - start_i)/4)*EXPLORER_GRID_H;
                    if (rel_x >= ix && rel_x < ix+50 && rel_y >= iy && rel_y < iy+50) {
                        static uint32_t last_click_time = 0; static fs_node_t* last_clicked = 0;
                        uint32_t current_time = timer_ticks;
                        if (last_clicked == children[i] && (current_time - last_click_time) < 30) {
                            if (children[i]->type == FS_DIRECTORY) { ed->current_dir = children[i]; ed->selected_node = 0; ed->scroll = 0; }
                            else { launch_associated_app(children[i]); }
                        } else { ed->selected_node = children[i]; }
                        dragging_file_source = win;
                        dragging_file_node = children[i];
                        last_clicked = children[i]; last_click_time = current_time;
                        update_explorer_view(win);
                        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                        return 1;
                    }
                }
            }
        }
        
        // Handle sound test window clicks
        if (win->type == WINDOW_TYPE_SOUND_TEST && win->data) {
            uint32_t rel_x = x - win->x - 1; uint32_t rel_y = y - win->y - TITLE_BAR_HEIGHT - 1;
            sound_test_state_t* st = (sound_test_state_t*)win->data;
            uint32_t btn_w = 100;
            uint32_t btn_h = 40;
            uint32_t btn_spacing = 10;
            uint32_t start_y = TITLE_BAR_HEIGHT + 50;
            
            // Check tone selection buttons
            for (int i = 0; i < 5; i++) {
                uint32_t btn_x = 20 + (i % 2) * (btn_w + btn_spacing);
                uint32_t btn_y = start_y + (i / 2) * (btn_h + btn_spacing);
                
                if (rel_x >= btn_x && rel_x < btn_x + btn_w && rel_y >= btn_y && rel_y < btn_y + btn_h) {
                    st->selected_tone = i;
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
            }
            
            // Check play button
            uint32_t play_x = 20;
            uint32_t play_y = start_y + 3 * (btn_h + btn_spacing);
            if (rel_x >= play_x && rel_x < play_x + btn_w * 2 + btn_spacing && rel_y >= play_y && rel_y < play_y + btn_h) {
                // Play the selected tone
                extern void speaker_play_tone(uint32_t frequency, uint32_t duration_ms);
                uint32_t tone_freqs[5] = {262, 330, 392, 523, 1047};
                if (st->selected_tone >= 0 && st->selected_tone < 5) {
                    speaker_play_tone(tone_freqs[st->selected_tone], 1000);
                }
                return 1;
                }
            }

        if (win->type == WINDOW_TYPE_CALCULATOR && win->data) {
            uint32_t rel_x = x - win->x - 1;
            uint32_t rel_y = y - win->y - TITLE_BAR_HEIGHT - 1;
            uint32_t btn_w = 50;
            uint32_t btn_h = 30;
            uint32_t btn_spacing = 5;
            uint32_t start_y = TITLE_BAR_HEIGHT + 50;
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
                    if (rel_x >= btn_x && rel_x < btn_x + btn_w && rel_y >= btn_y && rel_y < btn_y + btn_h) {
                        extern void calculator_input_char(window_t* win, char c);
                        calculator_input_char(win, buttons[row][col][0]);
                        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                        return 1;
                    }
                }
            }
        }

        if (win->type == WINDOW_TYPE_INSTALLER && win->data) {
            uint32_t rel_x = x - win->x - 1;
            uint32_t rel_y = y - win->y - TITLE_BAR_HEIGHT - 1;
            if (handle_installer_click(win, rel_x, rel_y)) {
                return 1;
            }
        }

        if (win->type == WINDOW_TYPE_TASK_MANAGER && win->data) {
            uint32_t rel_x = x - win->x - 1;
            uint32_t rel_y = y - win->y - TITLE_BAR_HEIGHT - 1;
            task_manager_state_t* tm = (task_manager_state_t*)win->data;
            
            // Handle Close button click
            uint32_t btn_y = win->allocated_height - 35;
            uint32_t btn_x = win->allocated_width - 120;
            if (rel_x >= btn_x && rel_x < btn_x + 100 && rel_y >= btn_y && rel_y < btn_y + 25) {
                window_t* target = task_manager_get_selected_window(tm);
                if (target) {
                    target->visible = 0;
                    target->minimized = 0;
                    target->focused = 0;
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
            }

            // Handle Restart button click
            uint32_t restart_x = win->allocated_width - 230;
            if (rel_x >= restart_x && rel_x < restart_x + 100 && rel_y >= btn_y && rel_y < btn_y + 25) {
                task_manager_restart_selected(win);
                return 1;
            }
            
            // Handle row selection
            uint32_t table_y = 40;
            uint32_t row_height = 20;
            if (rel_y >= table_y + row_height + 4 && rel_y < win->allocated_height - 40) {
                int row = (rel_y - (table_y + row_height + 4)) / row_height;
                if (row >= 0 && row < 10) {
                    tm->selected_row = row;
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
            }
        }

        if (win->type == WINDOW_TYPE_SETTINGS && win->data) {
            uint32_t rel_x = x - win->x - 1;
            uint32_t rel_y = y - win->y - TITLE_BAR_HEIGHT - 1;
            control_panel_state_t* cp = (control_panel_state_t*)win->data;
            
            // Handle tab clicks
            uint32_t tab_y = 40;
            uint32_t tab_width = 80;
            if (rel_y >= tab_y && rel_y < tab_y + 30) {
                for (int i = 0; i < 6; i++) {
                    uint32_t tab_x = 10 + (i * tab_width);
                    if (rel_x >= tab_x && rel_x < tab_x + tab_width - 5) {
                        cp->selected_tab = i;
                        settings_capture_from_state(cp);
                        settings_save();
                        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                        return 1;
                    }
                }
            }
            
            uint32_t content_y = tab_y + 40;

            if (cp->selected_tab == 5 && rel_x >= 20 && rel_x < 440 &&
                rel_y >= content_y+24 && rel_y < content_y+184) {
                unsigned row=(rel_y-content_y-24)/32;
                if (row==0) desktop_preferences.accent=(desktop_preferences.accent+1)%4;
                else if (row==1) desktop_preferences.wallpaper=(desktop_preferences.wallpaper+1)%3;
                else if (row==2) desktop_preferences.high_contrast ^= 1;
                else if (row==3) desktop_preferences.large_text ^= 1;
                else if (row==4) desktop_preferences.reduced_motion ^= 1;
                else return 1;
                if (desktop_preferences_save()) desktop_notify("Desktop settings","Preferences saved.");
                else desktop_notify("Desktop settings","Could not save preferences.");
                if (desktop_preferences.reduced_motion) { cancel_window_effect(); menu_fading=0; }
                gui_request_full_redraw();
                return 1;
            }
            // Handle System tab controls (startup app selection)
            if (cp->selected_tab == 0) {
                // Left button: change selection backwards
                if (rel_x >= 130 && rel_x < 154 && rel_y >= content_y + 96 && rel_y < content_y + 120) {
                    if (cp->startup_app > 0) cp->startup_app--; else cp->startup_app = 3;
                    settings_capture_from_state(cp);
                    settings_save();
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
                // Right button: change selection forwards
                if (rel_x >= 220 && rel_x < 244 && rel_y >= content_y + 96 && rel_y < content_y + 120) {
                    cp->startup_app = (cp->startup_app + 1) % 4;
                    settings_capture_from_state(cp);
                    settings_save();
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
                // Timezone left/right controls
                if (rel_x >= 130 && rel_x < 154 && rel_y >= content_y + 126 && rel_y < content_y + 150) {
                    // decrease timezone by 1 hour
                    cp->timezone_offset_minutes -= 60;
                    if (cp->timezone_offset_minutes < -12*60) cp->timezone_offset_minutes = -12*60;
                    settings_capture_from_state(cp);
                    settings_save();
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
                if (rel_x >= 220 && rel_x < 244 && rel_y >= content_y + 126 && rel_y < content_y + 150) {
                    // increase timezone by 1 hour
                    cp->timezone_offset_minutes += 60;
                    if (cp->timezone_offset_minutes > 14*60) cp->timezone_offset_minutes = 14*60;
                    settings_capture_from_state(cp);
                    settings_save();
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
                // Time format toggle (24h / 12h)
                if (rel_x >= 140 && rel_x < 200 && rel_y >= content_y + 156 && rel_y < content_y + 180) {
                    cp->time_24h = !cp->time_24h;
                    settings_capture_from_state(cp);
                    settings_save();
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
            }
            
            // Handle Mouse tab controls
            if (cp->selected_tab == 1) {
                if (rel_x >= 180 && rel_x < 210 && rel_y >= content_y + 25 && rel_y < content_y + 50) {
                    if (cp->mouse_speed > 1) cp->mouse_speed--;
                    settings_capture_from_state(cp);
                    settings_save();
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
                if (rel_x >= 220 && rel_x < 250 && rel_y >= content_y + 25 && rel_y < content_y + 50) {
                    if (cp->mouse_speed < 10) cp->mouse_speed++;
                    settings_capture_from_state(cp);
                    settings_save();
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
            }
            
            // Handle Sound tab controls
            if (cp->selected_tab == 2) {
                if (rel_x >= 330 && rel_x < 360 && rel_y >= content_y + 25 && rel_y < content_y + 50) {
                    if (cp->volume > 0) cp->volume -= 10;
                    settings_capture_from_state(cp);
                    settings_save();
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
                if (rel_x >= 370 && rel_x < 400 && rel_y >= content_y + 25 && rel_y < content_y + 50) {
                    if (cp->volume < 100) cp->volume += 10;
                    settings_capture_from_state(cp);
                    settings_save();
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
            }

            // Handle Display tab controls (resolution selection)
            if (cp->selected_tab == 3) {
                // Left: previous resolution
                if (rel_x >= 130 && rel_x < 154 && rel_y >= content_y + 26 && rel_y < content_y + 50) {
                    const int res_count = 7;
                    const uint32_t res_w[7] = {800, 1024, 1280, 1280, 1366, 1600, 1920};
                    const uint32_t res_h[7] = {600, 768, 720, 1024, 768, 900, 1080};
                    int cur = 0;
                    for (int i = 0; i < res_count; i++) {
                        if ((uint32_t)cp->resolution_width == res_w[i] && (uint32_t)cp->resolution_height == res_h[i]) { cur = i; break; }
                    }
                    cur = (cur + res_count - 1) % res_count;
                    cp->resolution_width = (int)res_w[cur];
                    cp->resolution_height = (int)res_h[cur];
                    settings_capture_from_state(cp);
                    settings_save();
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
                // Right: next resolution
                if (rel_x >= 220 && rel_x < 244 && rel_y >= content_y + 26 && rel_y < content_y + 50) {
                    const int res_count = 7;
                    const uint32_t res_w[7] = {800, 1024, 1280, 1280, 1366, 1600, 1920};
                    const uint32_t res_h[7] = {600, 768, 720, 1024, 768, 900, 1080};
                    int cur = 0;
                    for (int i = 0; i < res_count; i++) {
                        if ((uint32_t)cp->resolution_width == res_w[i] && (uint32_t)cp->resolution_height == res_h[i]) { cur = i; break; }
                    }
                    cur = (cur + 1) % res_count;
                    cp->resolution_width = (int)res_w[cur];
                    cp->resolution_height = (int)res_h[cur];
                    settings_capture_from_state(cp);
                    settings_save();
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
            }

            if (cp->selected_tab == 4) {
                if (rel_x >= 250 && rel_x < 274 && rel_y >= content_y + 26 && rel_y < content_y + 50) {
                    uint32_t last = cp->net_ip & 0xFF;
                    if (last < 254) last++;
                    cp->net_ip = (cp->net_ip & 0xFFFFFF00) | last;
                    settings_capture_from_state(cp);
                    settings_save();
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
                if (rel_x >= 280 && rel_x < 304 && rel_y >= content_y + 26 && rel_y < content_y + 50) {
                    uint32_t last = cp->net_ip & 0xFF;
                    if (last > 1) last--;
                    cp->net_ip = (cp->net_ip & 0xFFFFFF00) | last;
                    settings_capture_from_state(cp);
                    settings_save();
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
            }
        }

        if (win->type == WINDOW_TYPE_APP_STORE && win->data)
            return store_click(win, x - win->x - 1, y - win->y - TITLE_BAR_HEIGHT - 1);
        if (win->type == WINDOW_TYPE_BROWSER && win->data) {
            uint32_t rel_x = x - win->x - 1;
            uint32_t rel_y = y - win->y - TITLE_BAR_HEIGHT - 1;
            if (browser_handle_click(win, rel_x, rel_y)) {
                win->dirty = 1;
                extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                return 1;
            }
        }

        if (win->type == WINDOW_TYPE_FILE_DIALOG && win->data) {
            uint32_t rel_x = x - win->x - 1;
            uint32_t rel_y = y - win->y - TITLE_BAR_HEIGHT - 1;
            file_dialog_state_t* fd = (file_dialog_state_t*)win->data;
            
            if (rel_x >= win->allocated_width - 65 && rel_x < win->allocated_width - 15 && rel_y >= 12 && rel_y < 30) {
                if (fd->current_dir && fd->current_dir->parent >= 0) {
                    fs_node_t* parent = fs_get_node(fd->current_dir->parent);
                    if (parent) file_dialog_navigate_to(win, fd, parent);
                }
                return 1;
            }

            // Handle file list clicks
            uint32_t list_y = 40;
            uint32_t list_h = 200;
            if (rel_x >= 10 && rel_x < win->allocated_width - 10 && rel_y >= list_y && rel_y < list_y + list_h) {
                uint32_t row_h = 20;
                int row = (rel_y - list_y - 10) / row_h;
                if (row >= 0 && row < 10) {
                    fd->selected_index = row;
                    fs_node_t* selected = file_dialog_selected_node(fd);
                    if (selected && selected->type == FS_FILE) {
                        file_dialog_set_filename(fd, selected->name);
                    } else if (selected && selected->type == FS_DIRECTORY) {
                        file_dialog_set_filename(fd, selected->name);
                    }
                    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                    return 1;
                }
            }
            
            // Handle button clicks
            uint32_t input_y = list_y + list_h + 10;
            uint32_t btn_y = input_y + 55;
            
            // Cancel button
            if (rel_x >= win->allocated_width - 60 && rel_x < win->allocated_width - 10 && rel_y >= btn_y && rel_y < btn_y + 30) {
                win->visible = 0;
                extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                return 1;
            }
            
            // Open/Save button
            if (rel_x >= win->allocated_width - 120 && rel_x < win->allocated_width - 70 && rel_y >= btn_y && rel_y < btn_y + 30) {
                if (fd->mode == 0) {
                    file_dialog_open_selected(win, fd);
                } else {
                    file_dialog_save_current(win, fd);
                }
                return 1;
            }
        }

        if (win->type == WINDOW_TYPE_CONFIRM_DIALOG && win->data) {
            uint32_t rel_x = x - win->x - 1;
            uint32_t rel_y = y - win->y - TITLE_BAR_HEIGHT - 1;
            confirm_dialog_state_t* cd = (confirm_dialog_state_t*)win->data;
            
            uint32_t btn_y = 100;
            
            // No button
            if (rel_x >= win->allocated_width - 60 && rel_x < win->allocated_width - 10 && rel_y >= btn_y && rel_y < btn_y + 30) {
                cd->result = 2;
                win->visible = 0;
                extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                return 1;
            }
            
            // Yes button
            if (rel_x >= win->allocated_width - 120 && rel_x < win->allocated_width - 70 && rel_y >= btn_y && rel_y < btn_y + 30) {
                cd->result = 1;
                win->visible = 0;
                extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                
                if (cd->launch_handle) {
                    fs_node_t* file = fs_node_from_handle(cd->launch_handle);
                    if (file) {
                        approved_launch_handle = cd->launch_handle;
                        launch_associated_app(file);
                        approved_launch_handle = 0;
                    }
                    return 1;
                }
                // Perform the deletion if there's a pending node
                if (cd->delete_handle) {
                    fs_node_t* node = fs_node_from_handle(cd->delete_handle);
                    if (node && fs_delete(node) == 0) fs_sync();
                    // Refresh the explorer view
                    for (int i = 0; i < window_count; i++) {
                        if (windows[i]->type == WINDOW_TYPE_EXPLORER && windows[i]->visible) {
                            update_explorer_view(windows[i]);
                        }
                    }
                }
                return 1;
            }
        }

        if (win->type == WINDOW_TYPE_PROPERTIES_DIALOG && win->data) {
            // Properties dialog closes on any click inside the window
            win->visible = 0;
            extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
            return 1;
        }
    }

    // Handle volume icon click
    uint32_t tray_w = 138;
    uint32_t tray_x = screen_w - tray_w - TASKBAR_SIDE_MARGIN;
    uint32_t tray_y = screen_h - taskbar.height + 8;
    if (x >= tray_x + 8 && x < tray_x + 24 && y >= tray_y + 4 && y < tray_y + 20) {
        taskbar.volume_popup_open = !taskbar.volume_popup_open;
        if (taskbar.start_menu_open) {
            taskbar.start_menu_open = 0;
            damage_start_menu();
        }
        gui_request_damage(screen_w - 156 - TASKBAR_SIDE_MARGIN,
                           screen_h - taskbar.height - 152, 156, 140);
        gui_request_taskbar_redraw();
        return 1;
    }
    
    // Close volume popup if clicking outside
    if (taskbar.volume_popup_open) {
        uint32_t popup_w = 156;
        uint32_t popup_h = 140;
        uint32_t popup_x = screen_w - popup_w - TASKBAR_SIDE_MARGIN;
        uint32_t popup_y = screen_h - taskbar.height - popup_h - 12;
        if (!(x >= popup_x && x < popup_x + popup_w && y >= popup_y && y < popup_y + popup_h)) {
            taskbar.volume_popup_open = 0;
            gui_request_damage(popup_x, popup_y, popup_w, popup_h);
            gui_request_taskbar_redraw();
            return 1;
        }
    }

    if (taskbar.start_menu_open) {
        uint32_t sm_x = TASKBAR_SIDE_MARGIN;
        uint32_t sm_y = screen_h - taskbar.height - START_MENU_HEIGHT - 8;
        if (x >= sm_x && x < sm_x + START_MENU_WIDTH) {
        if (y >= sm_y && y < sm_y + START_MENU_HEIGHT) {
            // Check for scroll button clicks
            if (x < sm_x + 30) {
                if (y < sm_y + 30 && taskbar.start_menu_scroll > 0) {
                    taskbar.start_menu_scroll--;
                    damage_start_menu();
                    return 1;
                }
                if (y > sm_y + START_MENU_HEIGHT - 30 && start_item_at(taskbar.start_menu_scroll + 8) >= 0) {
                    taskbar.start_menu_scroll++;
                    damage_start_menu();
                    return 1;
                }
            }
            
            if (y < sm_y+36 || y >= sm_y+36+8*32) return 1;
            int item=start_item_at((y-sm_y-36)/32+taskbar.start_menu_scroll);
            if (item<0) return 1;
            if (item == 0) launch_file_explorer(fs_get_root());
            else if (item == 1) launch_text_editor(NULL);
            else if (item == 2) launch_terminal();
            else if (item == 3) launch_calculator();
            else if (item == 4) launch_notepad();
            else if (item == 5) launch_sound_test();
            else if (item == 6) launch_snake();
            else if (item == 7) launch_pong();
            else if (item == 8) launch_geometry_dash();
            else if (item == 9) launch_installer();
            else if (item == 10) launch_settings();
            else if (item == 11) launch_task_manager();
            else if (item == 12) launch_browser();
            else if (item == 13) power_shutdown();
            else if (item == 14) power_restart();
            else if (item == 15) launch_file_dialog(0);
            else if (item == 16) launch_file_dialog(1);
            else if (item == 17) launch_app_store();
            else if (item == 18) launch_studio();
            else if (item >= START_STORE_BASE) {
                fs_node_t *file = start_store_file(item);
                if (file) {
                    serial_write_string("START: opening Store app ");
                    serial_write_string(file->name);
                    serial_write_string("\r\n");
                    launch_associated_app(file);
                }
            }
            
            taskbar.start_menu_open = 0;
            damage_start_menu();
            return 1;
        }
        }
    }

    if (y >= screen_h - taskbar.height) {
        if (x >= taskbar.start_button_x && x < taskbar.start_button_x + taskbar.start_button_width &&
            y >= taskbar.start_button_y && y < taskbar.start_button_y + taskbar.start_button_height) {
            taskbar.start_menu_open = !taskbar.start_menu_open;
            start_query[0]=0; taskbar.start_menu_scroll=0;
            if (taskbar.start_menu_open) {
                taskbar.volume_popup_open = 0;
                menu_fading = !desktop_preferences.reduced_motion; menu_fade_start = frame_clock_ticks;
            } else menu_fading = 0;
            damage_start_menu();
            return 1;
        }
        // Terminal button (at x=70)
        uint32_t shell_x = taskbar.start_button_x + taskbar.start_button_width + 2;
        uint32_t shell_y = taskbar.start_button_y + 7;
        if (x >= shell_x && x < shell_x + 28 && y >= shell_y && y < shell_y + 26) {
            void launch_terminal();
            launch_terminal();
            extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
            return 1;
        }
        uint32_t tab_x = taskbar.start_button_x + taskbar.start_button_width + 38;
        uint32_t tab_y = taskbar.start_button_y + 4;
        uint32_t tab_w = TASKBAR_TAB_WIDTH;
        uint32_t tab_h = taskbar.start_button_height - 8;
        for (int i = 0; i < window_count; i++) {
            if (!windows[i]->visible && !windows[i]->minimized) continue;
            
            if (x >= tab_x && x < tab_x + tab_w && y >= tab_y && y < tab_y + tab_h) {
                // Toggle minimize/restore on click
                if (windows[i]->visible && windows[i]->focused && !windows[i]->minimized) {
                    // Window is focused and visible - minimize it
                    start_window_effect(windows[i], window_rect(windows[i]), tab_rect(windows[i]));
                    damage_window(windows[i]);
                    windows[i]->visible = 0;
                    windows[i]->minimized = 1;
                    windows[i]->focused = 0;
                    gui_refocus_topmost(windows[i]);
                    gui_request_taskbar_redraw();
                } else {
                    // Restore and bring to front
                    start_window_effect(windows[i], tab_rect(windows[i]), window_rect(windows[i]));
                    windows[i]->visible = 1;
                    windows[i]->minimized = 0;
                    bring_to_front(windows[i]);
                    damage_window(windows[i]);
                    gui_request_taskbar_redraw();
                }
                extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
                return 1;
            }
            tab_x += tab_w + 8;
        }
    }
    
    for (int i = 0; i < DESKTOP_ICON_COUNT; i++) {
        if (x >= icons[i].x && x < icons[i].x + DESKTOP_GRID_SIZE && y >= icons[i].y && y < icons[i].y + DESKTOP_GRID_SIZE) {
            icons[i].selected = 1; dragging_icon_index = i;
            drag_offset_x = (int32_t)x - (int32_t)icons[i].x; drag_offset_y = (int32_t)y - (int32_t)icons[i].y;
            switch(i) {
                case 0: launch_file_explorer(fs_get_root()); break;
                case 1: launch_text_editor(NULL); break;
                case 3: launch_installer(); break;
                case DESKTOP_STUDIO_ICON: launch_studio(); break;
            }
            gui_request_damage(icons[i].x, icons[i].y, DESKTOP_GRID_SIZE, DESKTOP_GRID_SIZE);
            return 1;
        }
    }
    return 0;
}

// A window_t* held across mouse events can dangle if the window is destroyed
// mid-gesture (close button, task manager, owning process exit). Validate the
// pointer is still a live window before touching it.
static int window_alive(window_t* w) {
    extern window_t* windows[];
    extern int window_count;
    if (!w) return 0;
    for (int i = 0; i < window_count; i++) if (windows[i] == w) return 1;
    return 0;
}

int handle_mouse_drag(uint32_t x, uint32_t y) {
    // ring-3 app content drag -> coalesced MOVE events (button stays held)
    if (app_drag_window) {
        if (!window_alive(app_drag_window)) { app_drag_window = 0; }
        else {
            int32_t rel_x = (int32_t)x - (int32_t)app_drag_window->x - 1;
            int32_t rel_y = (int32_t)y - (int32_t)app_drag_window->y - TITLE_BAR_HEIGHT - 1;
            gui_push_move_event(app_drag_window, (uint32_t)rel_x,
                                (uint32_t)rel_y, mouse_buttons);
        }
    }
    if (resizing_window && !window_alive(resizing_window)) {
        resizing_window = 0;
        resize_edge = 0;
    }
    if (dragging_window && !window_alive(dragging_window)) dragging_window = 0;
    if (resizing_window) {
        int32_t dx = (int32_t)x - resize_start_x;
        int32_t dy = (int32_t)y - resize_start_y;
        // Compute in signed space â€” uint32 underflows to a huge size.
        int32_t nw = (int32_t)resize_start_width;
        int32_t nh = (int32_t)resize_start_height;
        int32_t new_x = (int32_t)resizing_window->x;
        int32_t new_y = (int32_t)resizing_window->y;

        // Calculate new dimensions based on which edge is being dragged
        if (resize_edge == 1 || resize_edge == 3) { // right or bottom-right
            nw += dx;
        }
        if (resize_edge == 2 || resize_edge == 3) { // bottom or bottom-right
            nh += dy;
        }
        if (resize_edge == 4) { // left
            nw -= dx;
            new_x += dx;
        }
        if (resize_edge == 5) { // top
            nh -= dy;
            new_y += dy;
        }

        // Enforce minimum size and keep the frame on-screen
        if (nw < 200) nw = 200;
        if (nh < 150) nh = 150;
        if (new_x < 0) new_x = 0;
        if (new_y < 0) new_y = 0;
        uint32_t new_width = (uint32_t)nw;
        uint32_t new_height = (uint32_t)nh;
        
        damage_window(resizing_window);
        // Apply new dimensions
        if (resize_edge == 4) {
            resizing_window->x = new_x;
        }
        if (resize_edge == 5) {
            resizing_window->y = new_y;
        }
        
        if (new_width != resizing_window->width || new_height != resizing_window->height) {
            resizing_window->width = new_width;
            resizing_window->height = new_height;
            void reallocate_window_buffer(window_t*, uint32_t, uint32_t);
            reallocate_window_buffer(resizing_window, new_width, new_height);
            
            // Re-render window content
            if (resizing_window->on_resize) resizing_window->on_resize(resizing_window);
            else if (resizing_window->type == WINDOW_TYPE_EXPLORER) update_explorer_view(resizing_window);
            
            damage_window(resizing_window);
        }
        return 1;
    }
    
    if (dragging_window) {
        // Compute in signed space â€” dragging left/above the grab offset must
        // clamp to the screen, not wrap x/y to ~0xFFFFFFFF and scribble the
        // framebuffer at garbage offsets.
        int32_t nx = (int32_t)x - drag_offset_x;
        int32_t ny = (int32_t)y - drag_offset_y;
        if (nx < 0) nx = 0;
        if (ny < 0) ny = 0;
        damage_window(dragging_window);
        dragging_window->x = (uint32_t)nx;
        dragging_window->y = (uint32_t)ny;
        
        uint32_t sw=get_screen_width();
        set_snap_kind(y < 16 ? 3 : x < 16 ? 1 : x >= sw-16 ? 2 : 0);
        damage_window(dragging_window);
        return 1;
    }
    return 0;
}

int handle_mouse_release(uint32_t x, uint32_t y, uint8_t btn) {
    // ring-3 app content drag -> final UP event
    if (app_drag_window) {
        if (window_alive(app_drag_window)) {
            int32_t rel_x = (int32_t)x - (int32_t)app_drag_window->x - 1;
            int32_t rel_y = (int32_t)y - (int32_t)app_drag_window->y - TITLE_BAR_HEIGHT - 1;
            gui_push_event(app_drag_window, APP_EVT_MOUSE_UP, (uint32_t)rel_x,
                           (uint32_t)rel_y, btn);
        }
        app_drag_window = 0;
    }
    if (dragging_file_source && !window_alive(dragging_file_source)) {
        dragging_file_source = 0;
        dragging_file_node = 0;
    }
    if (dragging_file_source && dragging_file_node) {
        window_t* drop_win = find_window_at(x, y);
        if (drop_win && drop_win->type == WINDOW_TYPE_EXPLORER && drop_win->data && drop_win != dragging_file_source) {
            explorer_data_t* target_ed = (explorer_data_t*)drop_win->data;
            if (target_ed->current_dir && dragging_file_node->parent >= 0) {
                fs_move(dragging_file_node, target_ed->current_dir, dragging_file_node->name);
                fs_sync();
                update_explorer_view(dragging_file_source);
                update_explorer_view(drop_win);
                extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
            }
        }
    }

    // Stop any dragging or resizing
    if (dragging_window && snap_kind) commit_snap(dragging_window);
    set_snap_kind(0);
    dragging_window = 0;
    resizing_window = 0;
    resize_edge = 0;
    dragging_file_source = 0;
    dragging_file_node = 0;
    
    if (dragging_icon_index >= 0 && dragging_icon_index < DESKTOP_ICON_COUNT) {
        icons[dragging_icon_index].selected = 0;
    }
    dragging_icon_index = -1;
    // Ensure no icon remains selected
    for (int i = 0; i < DESKTOP_ICON_COUNT; i++) {
        if (icons[i].selected)
            gui_request_damage(icons[i].x, icons[i].y, DESKTOP_GRID_SIZE, DESKTOP_GRID_SIZE);
        icons[i].selected = 0;
    }
    return 1;
}

void cycle_windows(void) {
    if (window_count == 0) return;
    
    // Find the current focused window index
    int focused_index = -1;
    for (int i = 0; i < window_count; i++) {
        if (windows[i]->focused && windows[i]->visible) {
            focused_index = i;
            break;
        }
    }
    
    // Unfocus current window
    if (focused_index >= 0) {
        windows[focused_index]->focused = 0;
    }
    
    // Find next visible window to focus
    int next_index = (focused_index + 1) % window_count;
    int attempts = 0;
    while (attempts < window_count) {
        if (windows[next_index]->visible) {
            // Focus and bring to front
            windows[next_index]->focused = 1;
            bring_to_front(windows[next_index]);
            break;
        }
        next_index = (next_index + 1) % window_count;
        attempts++;
    }
    
    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
}

// App Impls
static void draw_folder_icon(window_t* win, uint32_t x, uint32_t y) {
    win_fill_rect(win, x, y, 14, 4, 0xDDAA00);
    win_fill_rect(win, x, y + 4, 28, 20, 0xFFCC33);
}

static void draw_file_icon(window_t* win, uint32_t x, uint32_t y) {
    win_fill_rect(win, x + 2, y, 24, 24, 0xFFFFFF);
}

static void update_explorer_view(window_t* win) {
    if (!win->data) return;
    explorer_data_t* ed = (explorer_data_t*)win->data;
    win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, 0xFAFAFA);
    
    // Address bar showing the current directory name
    win_fill_rect(win, 0, 0, win->allocated_width, 25, 0xDDDDDD);
    win_draw_rect(win, 0, 0, win->allocated_width, 25, COLOR_BLACK);

    fs_node_t *parts[16]; int count_parts=0;
    for (fs_node_t *p=ed->current_dir;p && count_parts<16;p=p->parent>=0 ? fs_get_node(p->parent) : 0)
        parts[count_parts++]=p;
    uint32_t bx=5;
    for (int i=count_parts-1;i>=0;i--) {
        const char *name=parts[i]->parent<0 ? "Root" : parts[i]->name;
        uint32_t len=0; while (name[len] && len<20) len++;
        if (bx+len*8+12 >= win->allocated_width-42) break;
        win_draw_string(win,bx,8,name,COLOR_BLACK); bx+=len*8+4;
        if (i) { win_draw_string(win,bx,8,">",COLOR_GRAY); bx+=12; }
    }

    // View toggle button
    uint32_t view_btn_x = win->allocated_width - 40;
    win_fill_rect(win, view_btn_x, 2, 35, 20, 0xCCCCCC);
    win_draw_rect(win, view_btn_x, 2, 35, 20, COLOR_BLACK);
    win_draw_string(win, view_btn_x + 5, 6, ed->view_mode ? "LIST" : "ICNS", COLOR_BLACK);

    // File operation buttons
    uint32_t op_y = 28;
    uint32_t op_btn_w = 40;
    uint32_t op_btn_h = 18;
    uint32_t op_spacing = 5;
    
    // Copy button
    win_fill_rect(win, 5, op_y, op_btn_w, op_btn_h, ed->operation_mode == 1 ? 0x00FF00 : 0xCCCCCC);
    win_draw_rect(win, 5, op_y, op_btn_w, op_btn_h, COLOR_BLACK);
    win_draw_string(win, 8, op_y + 3, "COPY", COLOR_BLACK);
    
    // Move button
    win_fill_rect(win, 5 + op_btn_w + op_spacing, op_y, op_btn_w, op_btn_h, ed->operation_mode == 2 ? 0x00FF00 : 0xCCCCCC);
    win_draw_rect(win, 5 + op_btn_w + op_spacing, op_y, op_btn_w, op_btn_h, COLOR_BLACK);
    win_draw_string(win, 8 + op_btn_w + op_spacing, op_y + 3, "MOVE", COLOR_BLACK);
    
    // Delete button
    win_fill_rect(win, 5 + (op_btn_w + op_spacing) * 2, op_y, op_btn_w, op_btn_h, ed->operation_mode == 3 ? 0xFF0000 : 0xCCCCCC);
    win_draw_rect(win, 5 + (op_btn_w + op_spacing) * 2, op_y, op_btn_w, op_btn_h, COLOR_BLACK);
    win_draw_string(win, 8 + (op_btn_w + op_spacing) * 2, op_y + 3, "DEL", COLOR_WHITE);
    
    // Properties button
    win_fill_rect(win, 5 + (op_btn_w + op_spacing) * 3, op_y, op_btn_w, op_btn_h, 0x5B8DEF);
    win_draw_rect(win, 5 + (op_btn_w + op_spacing) * 3, op_y, op_btn_w, op_btn_h, COLOR_BLACK);
    win_draw_string(win, 8 + (op_btn_w + op_spacing) * 3, op_y + 3, "PROP", COLOR_WHITE);

    if (win->allocated_width > 250) {
        win_fill_rect(win,190,28,56,18,0xCCCCCC);
        win_draw_rect(win,190,28,56,18,COLOR_BLACK);
        win_draw_string(win,194,31,ed->sort_mode==0 ? "Name" : ed->sort_mode==1 ? "Size" : "Type",COLOR_BLACK);
    }
    fs_node_t* items[FS_MAX_CHILDREN];
    int count = explorer_list(ed, items, FS_MAX_CHILDREN);
    
    // Details view (list mode)
    if (ed->view_mode == 1) {
        // Draw column headers
        uint32_t header_y = 50;
        uint32_t col_name_x = 10;
        uint32_t col_size_x = 200;
        uint32_t col_type_x = 300;
        
        win_fill_rect(win, 5, header_y, win->allocated_width - 10, 20, 0xD0D0D0);
        win_draw_rect(win, 5, header_y, win->allocated_width - 10, 20, COLOR_BLACK);
        win_draw_string(win, col_name_x, header_y + 6, "Name", COLOR_BLACK);
        win_draw_string(win, col_size_x, header_y + 6, "Size", COLOR_BLACK);
        win_draw_string(win, col_type_x, header_y + 6, "Type", COLOR_BLACK);
        
        // Draw file list (scrolled â€” ed->scroll is the first visible row)
        if (ed->scroll < 0) ed->scroll = 0;
        if (ed->scroll >= count && count > 0) ed->scroll = count - 1;
        uint32_t row_y = header_y + 25;
        for (int i = ed->scroll; i < count; i++) {
            if (row_y + 20 > win->allocated_height) break;
            
            // Highlight selected
            if (items[i] == ed->selected_node) {
                win_fill_rect(win, 5, row_y, win->allocated_width - 10, 18, 0x3399FF);
            }
            
            // Name
            char name[32];
            int j;
            for (j = 0; j < 31 && items[i]->name[j]; j++) name[j] = items[i]->name[j];
            name[j] = '\0';
            win_draw_string(win, col_name_x, row_y + 4, name, items[i] == ed->selected_node ? COLOR_WHITE : COLOR_BLACK);
            
            // Size
            char size_str[16];
            if (items[i]->type == FS_DIRECTORY) {
                util_strlcpy(size_str, "<DIR>", sizeof(size_str));
            } else {
                util_itoa(items[i]->size, size_str, 16);
            }
            win_draw_string(win, col_size_x, row_y + 4, size_str, items[i] == ed->selected_node ? COLOR_WHITE : COLOR_BLACK);
            
            // Type
            char type_str[16];
            if (items[i]->type == FS_DIRECTORY) {
                util_strlcpy(type_str, "Folder", sizeof(type_str));
            } else {
                int ftype = fs_get_file_type(items[i]);
                util_strlcpy(type_str, fs_get_file_type_name(ftype), sizeof(type_str));
            }
            win_draw_string(win, col_type_x, row_y + 4, type_str, items[i] == ed->selected_node ? COLOR_WHITE : COLOR_BLACK);
            
            row_y += 22;
        }
        // Scroll hint when list is longer than the window.
        if (ed->scroll > 0)
            win_draw_string(win, win->allocated_width - 60, header_y + 6, "^more", COLOR_BLACK);
        if (ed->scroll + (int)((win->allocated_height - header_y - 25) / 22) < count)
            win_draw_string(win, 8, win->allocated_height - 14, "v more (PgDn)", COLOR_BLACK);
    } else {
        // Icon grid view â€” ed->scroll is the first visible row (4 items each).
        if (ed->scroll < 0) ed->scroll = 0;
        int start_i = ed->scroll * 4;
        if (start_i >= count && count > 0) { ed->scroll = (count - 1) / 4; start_i = ed->scroll * 4; }
        for (int i = start_i; i < count; i++) {
            uint32_t ix = 20 + ((i - start_i)%4)*EXPLORER_GRID_W;
            uint32_t iy = 50 + ((i - start_i)/4)*EXPLORER_GRID_H;
            if (iy + 56 > win->allocated_height) break;
            // Highlight selected item
            if (items[i] == ed->selected_node) {
                win_fill_rect(win, ix - 2, iy - 2, 54, 54, 0x3366FF);
            }
            
            if (items[i]->type == FS_DIRECTORY) draw_folder_icon(win, ix, iy);
            else {
                win_fill_rect(win, ix + 4, iy, 20, 28, COLOR_WHITE);
                win_draw_rect(win, ix + 4, iy, 20, 28, COLOR_DARK_GRAY);
            }
            win_draw_string(win, ix, iy + 30, items[i]->name, COLOR_BLACK);
        }
    }
    if (ed->creating_file) {
        win_fill_rect(win, 50, 100, 250, 60, 0xFFFFCC);
        win_draw_rect(win, 50, 100, 250, 60, COLOR_BLACK);
        win_draw_string(win, 60, 110, "NEW FILE:", COLOR_BLACK);
        win_draw_string(win, 60, 135, ed->new_file_name, COLOR_BLUE);
    }
    
    // Show operation status
    if (ed->operation_mode > 0) {
        win_fill_rect(win, 50, 150, 300, 40, 0xFFFFCC);
        win_draw_rect(win, 50, 150, 300, 40, COLOR_BLACK);
        if (ed->operation_mode == 1) win_draw_string(win, 60, 160, "COPY: Select destination", COLOR_BLACK);
        else if (ed->operation_mode == 2) win_draw_string(win, 60, 160, "MOVE: Select destination", COLOR_BLACK);
        else if (ed->operation_mode == 3) win_draw_string(win, 60, 160, "DELETE: Click item to delete", COLOR_RED);
    }
    
    if (ed->context_open && win->allocated_width>=134 && win->allocated_height>=68) {
        uint32_t x=ed->context_x,y=ed->context_y;
        win_fill_rect(win,x,y,132,66,0xEEEEEE);
        win_draw_rect(win,x,y,132,66,0x333333);
        win_draw_string(win,x+8,y+5,"Open [O]",COLOR_BLACK);
        win_draw_string(win,x+8,y+26,"Properties [P]",COLOR_BLACK);
        win_draw_string(win,x+8,y+47,"Delete [D]",COLOR_BLACK);
    }
}

// Scroll an explorer window by delta rows (list rows / grid rows); clamped.
static void explorer_scroll(window_t* win, explorer_data_t* ed, int delta) {
    fs_node_t* items[FS_MAX_CHILDREN];
    int count = explorer_list(ed, items, FS_MAX_CHILDREN);
    int max_s;
    if (ed->view_mode == 1) {
        int vis = (int)(win->allocated_height - 75) / 22;
        if (vis < 1) vis = 1;
        max_s = count - vis;
    } else {
        int rows = (count + 3) / 4;
        int vrows = (int)(win->allocated_height - 50) / EXPLORER_GRID_H;
        if (vrows < 1) vrows = 1;
        max_s = rows - vrows;
    }
    if (max_s < 0) max_s = 0;
    ed->scroll += delta;
    if (ed->scroll < 0) ed->scroll = 0;
    if (ed->scroll > max_s) ed->scroll = max_s;
    update_explorer_view(win);
    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
}

static void explorer_select_step(window_t *win, explorer_data_t *ed, int delta) {
    fs_node_t *items[FS_MAX_CHILDREN]; int n=explorer_list(ed,items,FS_MAX_CHILDREN);
    if (!n) return;
    int i=-1;
    for (int j=0;j<n;j++) if (items[j]==ed->selected_node) { i=j; break; }
    i+=delta;
    if (i<0) i=0;
    if (i>=n) i=n-1;
    ed->selected_node=items[i];
    int row=ed->view_mode ? i : i/4;
    int visible=ed->view_mode ? ((int)win->allocated_height-75)/22 :
                                ((int)win->allocated_height-50)/EXPLORER_GRID_H;
    if (visible<1) visible=1;
    if (row<ed->scroll) ed->scroll=row;
    else if (row>=ed->scroll+visible) ed->scroll=row-visible+1;
    update_explorer_view(win);
}
void explorer_input_char(window_t* win, char c) {
    if (!win || !win->data) return;
    explorer_data_t* ed = (explorer_data_t*)win->data;
    if (ed->context_open) {
        fs_node_t *node=ed->selected_node;
        if (c==27) { ed->context_open=0; update_explorer_view(win); return; }
        if (node && fs_node_valid(node)) {
            if (c=='o' || c=='O' || c=='\n') {
                ed->context_open=0;
                if (node->type==FS_DIRECTORY) { ed->current_dir=node; ed->selected_node=0; ed->scroll=0; }
                else launch_associated_app(node);
            } else if (c=='p' || c=='P') { ed->context_open=0; launch_properties_dialog(node); }
            else if (c=='d' || c=='D') {
                ed->context_open=0; launch_delete_confirmation(node, "Delete selected item?");
            } else return;
            update_explorer_view(win); return;
        }
        ed->context_open=0; update_explorer_view(win); return;
    }
    if (!ed->creating_file && c=='\n' && ed->selected_node && fs_node_valid(ed->selected_node)) {
        fs_node_t *node=ed->selected_node;
        if (node->type==FS_DIRECTORY) { ed->current_dir=node; ed->selected_node=0; ed->scroll=0; }
        else launch_associated_app(node);
        update_explorer_view(win); return;
    }
    if (!ed->creating_file) {
        // Scroll keys: the keyboard layer emits arrows/Home/End/PgUp/PgDn as
        // ESC [ A/B/H/F and ESC [ 5~/6~. esc_state 0=idle, 1=saw ESC,
        // 2=in CSI, 100+digit = collected a CSI param digit, awaiting '~'.
        if (ed->esc_state == 0) {
            if (c == '\x1b') ed->esc_state = 1;
            else if (c == 'j' || c == 'J') explorer_scroll(win, ed, 1);
            else if (c == 'k' || c == 'K') explorer_scroll(win, ed, -1);
            return;
        }
        if (ed->esc_state == 1) { ed->esc_state = (c == '[') ? 2 : 0; return; }
        if (ed->esc_state == 2) {
            if (c >= '0' && c <= '9') { ed->esc_state = (uint8_t)(100 + (c - '0')); return; }
            ed->esc_state = 0;
            if (c == 'A') explorer_select_step(win, ed, -1);
            else if (c == 'B') explorer_select_step(win, ed, 1);
            else if (c == 'H') explorer_scroll(win, ed, -10000);
            else if (c == 'F') explorer_scroll(win, ed, 10000);
            return;
        }
        if (ed->esc_state >= 100) {
            int d = ed->esc_state - 100;
            ed->esc_state = 0;
            if (c == '~') {
                if (d == 5) explorer_scroll(win, ed, -10000 / 4);      // PgUp: -1 screen
                else if (d == 6) explorer_scroll(win, ed, 10000 / 4);  // PgDn: +1 screen
                else if (d == 1 || d == 7) explorer_scroll(win, ed, -10000);
                else if (d == 4 || d == 8) explorer_scroll(win, ed, 10000);
            }
            return;
        }
        return;
    }

    if (c == '\n') {
        if (ed->name_len > 0) {
            ed->new_file_name[ed->name_len] = '\0';
            update_explorer_view(win);
        }
    }
}

void file_dialog_input_char(window_t* win, char c) {
    if (!win || !win->data) return;
    file_dialog_state_t* fd = (file_dialog_state_t*)win->data;
    if (c != '\n') fd->overwrite_handle = 0;

    if (c == 0x03) { // Ctrl+C
        extern void clipboard_copy(const char* text, uint32_t len);
        if (fd->filename[0]) clipboard_copy(fd->filename, (uint32_t)util_strlen(fd->filename));
        return;
    } else if (c == 0x16) { // Ctrl+V
        extern void clipboard_paste(char* buffer, uint32_t max_len);
        extern uint32_t clipboard_get_size(void);
        uint32_t clip_size = clipboard_get_size();
        if (clip_size > 0) {
            char pasted[32];
            util_memset(pasted, 0, sizeof(pasted));
            clipboard_paste(pasted, sizeof(pasted));
            for (uint32_t i = 0; pasted[i] && util_strlen(fd->filename) < 31; i++) {
                uint32_t len = util_strlen(fd->filename);
                fd->filename[len] = pasted[i];
                fd->filename[len + 1] = '\0';
            }
        }
        return;
    } else if (c == '\b') {
        uint32_t len = util_strlen(fd->filename);
        if (len > 0) fd->filename[len - 1] = '\0';
        return;
    } else if (c == '\n') {
        if (fd->mode == 0) file_dialog_open_selected(win, fd);
        else file_dialog_save_current(win, fd);
        return;
    } else if (c == '\x1B') {
        win->visible = 0;
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
        return;
    }

    if (c >= 32 && c <= 126) {
        uint32_t len = util_strlen(fd->filename);
        if (len < sizeof(fd->filename) - 1) {
            fd->filename[len] = c;
            fd->filename[len + 1] = '\0';
        }
    }
}

void notepad_input_char(window_t* win, char c) {
    if (!win || !win->data) return;
    notepad_state_t* np = (notepad_state_t*)win->data;
    
    // Handle keyboard shortcuts for clipboard
    if (c == 0x03) { // Ctrl+C - Copy
        extern void clipboard_copy(const char* text, uint32_t len);
        if (np->buffer_len > 0) {
            clipboard_copy(np->buffer, np->buffer_len);
        }
        return;
    }
    else if (c == 0x16) { // Ctrl+V - Paste
        extern void clipboard_paste(char* buffer, uint32_t max_len);
        extern uint32_t clipboard_get_size(void);
        uint32_t clip_size = clipboard_get_size();
        if (clip_size > 0 && np->buffer_len + clip_size < 4095) {
            clipboard_paste(np->buffer + np->buffer_len, 4095 - np->buffer_len);
            uint32_t pasted_len = clipboard_get_size();
            if (np->buffer_len + pasted_len < 4095) {
                // Draw pasted text
                for (uint32_t i = 0; i < pasted_len; i++) {
                    char ch = np->buffer[np->buffer_len + i];
                    if (ch == '\n') {
                        np->cursor_row++;
                        np->cursor_col = 0;
                    } else if (ch >= 32 && ch <= 126) {
                        char tmp[2] = {ch, '\0'};
                        win_draw_string(win, np->cursor_col*8+20, np->cursor_row*10+40, tmp, COLOR_BLACK);
                        np->cursor_col++;
                    }
                }
                np->buffer_len += pasted_len;
            }
        }
        return;
    }
    else if (c == 0x18) { // Ctrl+X - Cut (copy and clear)
        extern void clipboard_copy(const char* text, uint32_t len);
        if (np->buffer_len > 0) {
            clipboard_copy(np->buffer, np->buffer_len);
            np->buffer_len = 0;
            np->cursor_row = 0;
            np->cursor_col = 0;
            // Clear notepad display
            win_fill_rect(win, 20, 40, win->width - 22, win->height - 42, 0xFFFFFF);
        }
        return;
    }
    
    if (c == '\n') {
        np->cursor_row++;
        np->cursor_col = 0;
    } else if (c == '\b') {
        if (np->buffer_len > 0) {
            np->buffer_len--;
            if (np->cursor_col > 0) np->cursor_col--;
            else if (np->cursor_row > 0) {
                np->cursor_row--;
                np->cursor_col = 0;
            }
            win_fill_rect(win, np->cursor_col * 8 + 20, np->cursor_row * 10 + 40, 8, 10, 0xFFFFFF);
        }
    } else if (np->buffer_len < 4095) {
        np->buffer[np->buffer_len++] = c;
        char tmp[2] = {c, '\0'};
        win_draw_string(win, np->cursor_col*8+20, np->cursor_row*10+40, tmp, COLOR_BLACK);
        np->cursor_col++;
    }
}

void snake_input_char(window_t* win, char c) {
    if (!win || !win->data) return;
    snake_state_t* snake = (snake_state_t*)win->data;
    
    if (snake->game_over && (c == 'r' || c == 'R')) {
        // Restart game
        util_memset(snake, 0, sizeof(snake_state_t));
        snake->snake_length = 3;
        snake->snake_x[0] = 10; snake->snake_y[0] = 10;
        snake->snake_x[1] = 9; snake->snake_y[1] = 10;
        snake->snake_x[2] = 8; snake->snake_y[2] = 10;
        snake->direction = 1;
        snake->food_x = 15; snake->food_y = 10;
        snake->game_over = 0;
        snake->score = 0;
        snake->running = 1;
    } else if (!snake->game_over) {
        if (c == 'w' || c == 'W') {
            if (snake->direction != 2) snake->direction = 0; // up
        } else if (c == 's' || c == 'S') {
            if (snake->direction != 0) snake->direction = 2; // down
        } else if (c == 'a' || c == 'A') {
            if (snake->direction != 1) snake->direction = 3; // left
        } else if (c == 'd' || c == 'D') {
            if (snake->direction != 3) snake->direction = 1; // right
        }
        // Move snake on any input
        snake_update_game(win);
    }
    extern volatile uint8_t gui_redraw_requested;
    gui_redraw_requested = 1;
}

void pong_input_char(window_t* win, char c) {
    if (!win || !win->data) return;
    pong_state_t* pong = (pong_state_t*)win->data;
    
    if (pong->game_over && (c == 'r' || c == 'R')) {
        // Restart game
        util_memset(pong, 0, sizeof(pong_state_t));
        pong->paddle1_y = 15;
        pong->paddle2_y = 15;
        pong->ball_x = 25;
        pong->ball_y = 15;
        pong->ball_dx = 1;
        pong->ball_dy = 1;
        pong->score1 = 0;
        pong->score2 = 0;
        pong->game_over = 0;
        pong->running = 1;
    } else if (!pong->game_over) {
        if (c == 'w' || c == 'W') {
            if (pong->paddle1_y > 0) pong->paddle1_y--;
        } else if (c == 's' || c == 'S') {
            if (pong->paddle1_y < 50) pong->paddle1_y++;
        } else if (c == 'i' || c == 'I') {
            if (pong->paddle2_y > 0) pong->paddle2_y--;
        } else if (c == 'k' || c == 'K') {
            if (pong->paddle2_y < 50) pong->paddle2_y++;
        }
    }
    extern volatile uint8_t gui_redraw_requested;
    gui_redraw_requested = 1;
}

void geometry_dash_input_char(window_t* win, char c) {
    if (!win || !win->data) return;
    geometry_dash_state_t* gd = (geometry_dash_state_t*)win->data;
    
    if (gd->game_over && (c == 'r' || c == 'R')) {
        // Restart game
        util_memset(gd, 0, sizeof(geometry_dash_state_t));
        gd->player_x = 5;
        gd->player_y = 20;
        gd->player_dy = 0;
        gd->jumping = 0;
        gd->obstacle_count = 0;
        gd->score = 0;
        gd->game_over = 0;
        gd->running = 1;
    } else if (!gd->game_over && (c == ' ' || c == '\n')) {
        // Jump
        if (!gd->jumping) {
            gd->jumping = 1;
            gd->player_dy = 5;
        }
    }
    extern volatile uint8_t gui_redraw_requested;
    gui_redraw_requested = 1;
}

void snake_update_game(window_t* win) {
    if (!win || !win->data) return;
    snake_state_t* snake = (snake_state_t*)win->data;
    
    if (snake->game_over || !snake->running) return;
    
    // Move snake
    for (int i = snake->snake_length - 1; i > 0; i--) {
        snake->snake_x[i] = snake->snake_x[i-1];
        snake->snake_y[i] = snake->snake_y[i-1];
    }
    
    // Move head based on direction
    if (snake->direction == 0) snake->snake_y[0]--; // up
    else if (snake->direction == 1) snake->snake_x[0]++; // right
    else if (snake->direction == 2) snake->snake_y[0]++; // down
    else if (snake->direction == 3) snake->snake_x[0]--; // left
    
    // Wall collision
    if (snake->snake_x[0] < 0 || snake->snake_x[0] >= 40 || snake->snake_y[0] < 0 || snake->snake_y[0] >= 30) {
        snake->game_over = 1;
        return;
    }
    
    // Self collision
    for (int i = 1; i < snake->snake_length; i++) {
        if (snake->snake_x[0] == snake->snake_x[i] && snake->snake_y[0] == snake->snake_y[i]) {
            snake->game_over = 1;
            return;
        }
    }
    
    // Food collision
    if (snake->snake_x[0] == snake->food_x && snake->snake_y[0] == snake->food_y) {
        snake->score += 10;
        snake->snake_length++;
        // Place new food
        snake->food_x = (timer_ticks % 38) + 1;
        snake->food_y = (timer_ticks % 28) + 1;
    }
}

void pong_update_game(window_t* win) {
    if (!win || !win->data) return;
    pong_state_t* pong = (pong_state_t*)win->data;
    
    if (pong->game_over || !pong->running) return;
    
    // Move ball
    pong->ball_x += pong->ball_dx;
    pong->ball_y += pong->ball_dy;
    
    // Wall collision (top/bottom)
    if (pong->ball_y <= 0 || pong->ball_y >= 30) {
        pong->ball_dy = -pong->ball_dy;
    }
    
    // Paddle collision
    if (pong->ball_x <= 2 && pong->ball_y >= pong->paddle1_y && pong->ball_y <= pong->paddle1_y + 6) {
        pong->ball_dx = 1;
    }
    if (pong->ball_x >= 47 && pong->ball_y >= pong->paddle2_y && pong->ball_y <= pong->paddle2_y + 6) {
        pong->ball_dx = -1;
    }
    
    // Score
    if (pong->ball_x < 0) {
        pong->score2++;
        pong->ball_x = 25; pong->ball_y = 15;
        pong->ball_dx = 1;
        if (pong->score2 >= 5) pong->game_over = 1;
    }
    if (pong->ball_x > 49) {
        pong->score1++;
        pong->ball_x = 25; pong->ball_y = 15;
        pong->ball_dx = -1;
        if (pong->score1 >= 5) pong->game_over = 1;
    }
}

void geometry_dash_update_game(window_t* win) {
    if (!win || !win->data) return;
    geometry_dash_state_t* gd = (geometry_dash_state_t*)win->data;
    
    if (gd->game_over || !gd->running) return;
    
    // Update jump physics
    if (gd->jumping) {
        gd->player_y += gd->player_dy;
        gd->player_dy -= 1; // Gravity
        if (gd->player_y <= 0) {
            gd->player_y = 0;
            gd->jumping = 0;
            gd->player_dy = 0;
        }
    }
    
    // Move obstacles
    for (int i = 0; i < gd->obstacle_count; i++) {
        gd->obstacles[i]--;
        // Collision detection (obstacles are now shorter)
        if (gd->obstacles[i] == gd->player_x && gd->player_y < 3) {
            gd->game_over = 1;
        }
        // Remove off-screen obstacles
        if (gd->obstacles[i] < 0) {
            for (int j = i; j < gd->obstacle_count - 1; j++) {
                gd->obstacles[j] = gd->obstacles[j+1];
            }
            gd->obstacle_count--;
            i--;
        }
    }
    
    // Add new obstacles (add on every update for testing)
    if (gd->obstacle_count < 10) {
        gd->obstacles[gd->obstacle_count++] = 45;
        gd->score++;
    }
}

void update_games() {
    extern window_t* windows[];
    extern int window_count;
    extern void draw_window(window_t* win);
    
    static int update_counter = 0;
    update_counter++;
    
    // Update games every 30 iterations to prevent UI glitching
    if (update_counter % 30 == 0) {
        // Check if we can find PONG windows
        for (int i = 0; i < window_count; i++) {
            if (windows[i]->visible && windows[i]->data && windows[i]->type == WINDOW_TYPE_PONG) {
                pong_update_game(windows[i]);
                gui_request_window_redraw(windows[i]);
            }
        }
        
        // Update geometry dash every 30 iterations
        for (int i = 0; i < window_count; i++) {
            if (windows[i]->visible && windows[i]->data && windows[i]->type == WINDOW_TYPE_GEOMETRY_DASH) {
                geometry_dash_update_game(windows[i]);
                gui_request_window_redraw(windows[i]);
            }
        }

        update_installers();
    }
}

void desktop_network_tick(void) {
    if (network_ping_is_diagnostic()) return;
    int status = network_get_ping_status();
    if (status != NET_PING_SUCCESS && status != NET_PING_TIMEOUT) {
        return;
    }

    extern window_t* windows[];
    extern int window_count;
    extern volatile uint8_t gui_redraw_requested;

    for (int i = 0; i < window_count; i++) {
        if (windows[i]->visible && windows[i]->type == WINDOW_TYPE_TERMINAL && windows[i]->data) {
            if (status == NET_PING_SUCCESS) {
                terminal_print(windows[i], "Reply from host.\n");
            } else {
                terminal_print(windows[i], "Request timed out.\n");
            }
        }
    }

    network_clear_ping_status();
    gui_redraw_requested = 1;
}

static void update_installer_copy(window_t* win) {
    if (!win || !win->data) return;
    installer_state_t* st = (installer_state_t*)win->data;
    if (!st->copying || st->completed || st->error) return;

    uint8_t sector_buf[512];
    uint32_t work_budget = 4;

    while (work_budget-- > 0 && st->copying && !st->completed && !st->error) {
        if (st->current_lba >= st->total_sectors) {
            st->copying = 0;
            st->completed = 1;
            break;
        }

        if (ata_read_sector_drive(0, st->current_lba, sector_buf) != 0) {
            st->copying = 0;
            st->error = 1;
            st->error_lba = st->current_lba;
            st->error_code = 1;
            break;
        }

        if (ata_write_sector_drive(st->target_drive, st->current_lba, sector_buf) != 0) {
            st->copying = 0;
            st->error = 1;
            st->error_lba = st->current_lba;
            st->error_code = 2;
            break;
        }

        st->current_lba++;
        st->copied_sectors = st->current_lba;
        if (st->current_lba >= st->total_sectors) {
            st->copying = 0;
            st->completed = 1;
            break;
        }
    }

    extern volatile uint8_t gui_redraw_requested;
    gui_redraw_requested = 1;
}

static window_t* task_manager_get_selected_window(task_manager_state_t* tm) {
    if (!tm) return 0;

    int visible_index = 0;
    for (int i = 0; i < window_count; i++) {
        window_t* w = windows[i];
        if (!w->visible && !w->minimized) continue;
        if (visible_index == tm->selected_row) {
            return w;
        }
        visible_index++;
    }

    return 0;
}

static void task_manager_restart_selected(window_t* manager_win) {
    if (!manager_win || !manager_win->data) return;

    task_manager_state_t* tm = (task_manager_state_t*)manager_win->data;
    window_t* target = task_manager_get_selected_window(tm);
    if (!target) return;

    uint32_t target_type = target->type;
    fs_node_t* restart_dir = 0;
    fs_node_t* restart_file = 0;

    if (target_type == WINDOW_TYPE_EXPLORER && target->data) {
        explorer_data_t* ed = (explorer_data_t*)target->data;
        restart_dir = ed->current_dir ? ed->current_dir : fs_get_root();
    } else if (target_type == WINDOW_TYPE_EDITOR && target->data) {
        editor_state_t* ed = (editor_state_t*)target->data;
        restart_file = ed->file;
    }

    destroy_window(target);

    switch (target_type) {
        case WINDOW_TYPE_EXPLORER:
            launch_file_explorer(restart_dir ? restart_dir : fs_get_root());
            break;
        case WINDOW_TYPE_EDITOR:
            launch_text_editor(restart_file);
            break;
        case WINDOW_TYPE_TERMINAL:
            launch_terminal();
            break;
        case WINDOW_TYPE_CALCULATOR:
            launch_calculator();
            break;
        case WINDOW_TYPE_NOTEPAD:
            launch_notepad();
            break;
        case WINDOW_TYPE_SOUND_TEST:
            launch_sound_test();
            break;
        case WINDOW_TYPE_SNAKE:
            launch_snake();
            break;
        case WINDOW_TYPE_PONG:
            launch_pong();
            break;
        case WINDOW_TYPE_GEOMETRY_DASH:
            launch_geometry_dash();
            break;
        case WINDOW_TYPE_INSTALLER:
            launch_installer();
            break;
        case WINDOW_TYPE_TASK_MANAGER:
            launch_task_manager();
            break;
        case WINDOW_TYPE_SETTINGS:
            launch_settings();
            break;
        case WINDOW_TYPE_LOG_VIEWER:
            launch_log_viewer();
            break;
        default:
            break;
    }

    extern volatile uint8_t gui_redraw_requested;
    gui_redraw_requested = 1;
}

void update_installers(void) {
    for (int i = 0; i < window_count; i++) {
        if (windows[i]->visible && windows[i]->data && windows[i]->type == WINDOW_TYPE_INSTALLER) {
            update_installer_copy(windows[i]);
        }
    }
}

void launch_file_explorer(fs_node_t* dir) {
    window_t* win = create_window(80, 60, 500, 380, "EXPLORER");
    if (win) { 
        win->type = WINDOW_TYPE_EXPLORER; 
        explorer_data_t* ed = (explorer_data_t*)gui_alloc_window_data(win, sizeof(explorer_data_t));
        if (!ed) { destroy_window(win); return; }
        ed->current_dir = dir;
        ed->operation_mode = 0;
        ed->selected_node = 0;
        ed->view_mode = 0; // 0=Icon, 1=Details
        ed->scroll = 0;
        ed->esc_state = 0;
        win->data = ed; 
        update_explorer_view(win); 
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

void launch_installer() {
    window_t* win = create_window(160, 120, 430, 300, "INSTALLER");
    if (win) {
        win->type = WINDOW_TYPE_INSTALLER;
        installer_state_t* st = (installer_state_t*)gui_alloc_window_data(win, sizeof(installer_state_t));
        if (st) {
            util_memset(st, 0, sizeof(installer_state_t));
            st->target_drive = 1;
            st->total_sectors = INSTALLER_CLONE_SECTORS;
            win->data = st;
        }
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

void launch_settings() {
    window_t* win = create_window(150, 100, 500, 400, "CONTROL PANEL");
    if (win) {
        win->type = WINDOW_TYPE_SETTINGS;
        control_panel_state_t* cp = (control_panel_state_t*)gui_alloc_window_data(win, sizeof(control_panel_state_t));
        if (cp) {
            util_memset(cp, 0, sizeof(control_panel_state_t));
            settings_apply_to_state(cp);
            win->data = cp;
        }
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

void launch_file_dialog(int mode) {
    window_t* win = create_window(200, 100, 400, 350, (mode == 0) ? "OPEN FILE" : "SAVE FILE");
    if (win) {
        win->type = WINDOW_TYPE_FILE_DIALOG;
        file_dialog_state_t* fd = (file_dialog_state_t*)gui_alloc_window_data(win, sizeof(file_dialog_state_t));
        if (fd) {
            util_memset(fd, 0, sizeof(file_dialog_state_t));
            fd->mode = mode;
            fd->selected_index = 0;
            fd->current_dir = fs_get_root();
            util_strlcpy(fd->filename, "", 32);
            win->data = fd;
        }
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

static fs_node_t* file_dialog_selected_node(file_dialog_state_t* fd) {
    if (!fd || !fd->current_dir) return 0;
    fs_node_t* children[16];
    int count = fs_list_dir(fd->current_dir, children, 16);
    if (fd->selected_index < 0 || fd->selected_index >= count) return 0;
    return children[fd->selected_index];
}

static void file_dialog_set_filename(file_dialog_state_t* fd, const char* name) {
    fd->overwrite_handle = 0;
    if (!fd) return;
    util_memset(fd->filename, 0, sizeof(fd->filename));
    if (name && name[0]) util_strlcpy(fd->filename, name, sizeof(fd->filename));
}

static void file_dialog_navigate_to(window_t* win, file_dialog_state_t* fd, fs_node_t* dir) {
    fd->overwrite_handle = 0;
    if (!fd || !dir || dir->type != FS_DIRECTORY) return;
    fd->current_dir = dir;
    fd->selected_index = 0;
    file_dialog_set_filename(fd, "");
    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    (void)win;
}

static void con_repaint_grid(window_t* win);

// Read-only console window that displays a launched process's stdout/stderr.
// Reuses the terminal's cell grid (8x10 chars) for rendering.
window_t* launch_console_window(const char* title) {
    window_t* win = create_window(140, 140, 520, 340, title);
    if (win) {
        win->type = WINDOW_TYPE_CONSOLE;
        terminal_state_t* st = (terminal_state_t*)gui_alloc_window_data(win, sizeof(terminal_state_t));
        if (st) {
            memset(st, 0, sizeof(terminal_state_t));
            st->use_grid = 1;
            st->con_color = COLOR_GREEN;
            win->data = st;
            win->on_resize = con_repaint_grid;
        }
        win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_BLACK);
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
    return win;
}

// ---- VT100 / ANSI escape support --------------------------------------
// A small CSI parser shared by console_window_write and terminal_print so
// full-screen apps (kilo, ncurses-style TUIs) can drive the console:
//   ESC[ H / f  cursor position      ESC[ A B C D E F G  cursor moves
//   ESC[ J      erase in display     ESC[ K              erase in line
//   ESC[ s / u  save / restore       ESC[ ?25 / ?1049    cursor vis / alt screen
//   ESC[ m      colors (ignored)     \r \b               carriage/backspace
static void con_scroll_up(window_t* win, terminal_state_t* st, int max_rows) {
    uint32_t rows = 10;
    uint32_t content_px = win->allocated_height * win->stride;
    memmove(win->framebuffer,
            (uint8_t*)win->framebuffer + (rows * win->stride * 4),
            (content_px - rows * win->stride) * 4);
    uint32_t* tail = (uint32_t*)((uint8_t*)win->framebuffer +
                     (win->allocated_height - rows) * win->stride * 4);
    uint32_t tail_px = rows * win->stride;
    for (uint32_t p = 0; p < tail_px; p++) tail[p] = 0;
    st->cursor_row = max_rows - 1;
    st->cursor_col = 0;
}

static void con_erase_eol(window_t* win, terminal_state_t* st, int max_cols) {
    win_fill_rect(win, 5 + (int)st->cursor_col * 8, 5 + (int)st->cursor_row * 10,
                  (max_cols - (int)st->cursor_col) * 8, 10, COLOR_BLACK);
}

// ---- retained grid mirroring (use_grid consoles only) ------------------
// Screen row r maps to grid row gbase + r; rows above gbase are scrollback.
static int con_gbase(terminal_state_t* st, int max_rows) {
    return (st->g_lines > max_rows) ? st->g_lines - max_rows : 0;
}
static void con_grid_put(terminal_state_t* st, int row, int col, char ch, int max_rows) {
    if (!st->use_grid) return;
    int gr = con_gbase(st, max_rows) + row;
    if (gr >= st->g_lines) {
        if (gr >= CON_GRID_ROWS) return;
        st->g_lines = gr + 1;                        // touch extends the buffer
    }
    if (col < CON_GRID_COLS) st->grid[gr][col] = ch;
}
// Screen scrolled one line at the bottom â€” append/shift the retained buffer.
static void con_grid_advance(terminal_state_t* st) {
    if (!st->use_grid) return;
    if (st->g_lines >= CON_GRID_ROWS)
        memmove(&st->grid[0], &st->grid[1], (CON_GRID_ROWS - 1) * CON_GRID_COLS);
    else
        st->g_lines++;
}
static void con_grid_erase_cells(terminal_state_t* st, int gr, int c0, int c1) {
    if (!st->use_grid || gr < 0 || gr >= CON_GRID_ROWS) return;
    if (c0 < 0) c0 = 0;
    if (c1 > CON_GRID_COLS) c1 = CON_GRID_COLS;
    if (c0 < c1) memset(&st->grid[gr][c0], 0, (uint32_t)(c1 - c0));
}
static void con_grid_erase_rows(terminal_state_t* st, int r0, int r1) {
    if (!st->use_grid) return;
    if (r0 < 0) r0 = 0;
    if (r1 >= CON_GRID_ROWS) r1 = CON_GRID_ROWS - 1;
    for (int r = r0; r <= r1; r++) memset(&st->grid[r][0], 0, CON_GRID_COLS);
}

// Repaint from the retained grid â€” used after resize/maximize and for
// scrollback viewing (view_off rows above the bottom).
static void con_repaint_grid(window_t* win) {
    if (!win || !win->data) return;
    terminal_state_t* st = (terminal_state_t*)win->data;
    if (!st->use_grid) return;
    int max_cols = (int)((win->allocated_width - 10) / 8);
    int max_rows = (int)((win->allocated_height - 10) / 10);
    if (max_cols < 1 || max_rows < 1) return;
    if (max_cols > CON_GRID_COLS) max_cols = CON_GRID_COLS;
    win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_BLACK);
    int end = st->g_lines - st->view_off;
    if (end > st->g_lines) end = st->g_lines;
    if (end < 0) end = 0;
    int start = end - max_rows;
    if (start < 0) start = 0;
    uint32_t color = st->con_color ? st->con_color : COLOR_GREEN;
    for (int gr = start; gr < end; gr++) {
        int sy = gr - start;
        for (int c = 0; c < max_cols; c++) {
            char ch = st->grid[gr][c];
            if (ch > ' ') {
                char tmp[2] = {ch, '\0'};
                win_draw_string(win, c * 8 + 5, sy * 10 + 5, tmp, color);
            }
        }
    }
    if (st->view_off > 0)
        win_draw_string(win, 8, win->allocated_height - 14,
                        "[scrollback - End to bottom]", COLOR_GRAY);
    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
}

// Scrollback navigation for console windows (ESC [ A/B/5~/6~/H/F + j/k).
void console_input_char(window_t* win, char c) {
    if (!win || !win->data) return;
    terminal_state_t* st = (terminal_state_t*)win->data;
    if (!st->use_grid) return;
    int max_rows = (int)((win->allocated_height - 10) / 10);
    int max_off = st->g_lines - 1;
    if (max_off < 0) max_off = 0;
    if (st->escape_state == 0) {
        if (c == '\x1b') st->escape_state = 1;
        else if (c == 'j' || c == 'J') st->view_off = (st->view_off > 0) ? st->view_off - 1 : 0;
        else if (c == 'k' || c == 'K') st->view_off++;
        else return;
    } else if (st->escape_state == 1) {
        st->escape_state = (c == '[') ? 2 : 0;
        return;
    } else if (st->escape_state == 2) {
        if (c >= '0' && c <= '9') { st->escape_state = (uint8_t)(100 + (c - '0')); return; }
        st->escape_state = 0;
        if (c == 'A') st->view_off++;
        else if (c == 'B') st->view_off = (st->view_off > 0) ? st->view_off - 1 : 0;
        else if (c == 'H') st->view_off = max_off;
        else if (c == 'F') st->view_off = 0;
        else return;
    } else if (st->escape_state >= 100) {
        int d = st->escape_state - 100;
        st->escape_state = 0;
        if (c == '~') {
            if (d == 5) st->view_off += max_rows;
            else if (d == 6) st->view_off -= max_rows;
            else if (d == 1 || d == 7) st->view_off = max_off;
            else if (d == 4 || d == 8) st->view_off = 0;
            else return;
        } else return;
    } else { st->escape_state = 0; return; }
    if (st->view_off < 0) st->view_off = 0;
    if (st->view_off > max_off) st->view_off = max_off;
    con_repaint_grid(win);
}

// Mirror a J/K erase (or alt-screen clear) into the retained grid.
static void con_grid_erase_csi(terminal_state_t* st, char fin, int p0,
                               int max_cols, int max_rows) {
    if (!st->use_grid) return;
    int gb = con_gbase(st, max_rows);
    int r = gb + (int)st->cursor_row;
    if (fin == 'J') {
        if (p0 == 2 || p0 == 3) {
            con_grid_erase_rows(st, gb, gb + max_rows - 1);
        } else if (p0 == 1) {
            con_grid_erase_rows(st, gb, r - 1);
            con_grid_erase_cells(st, r, 0, (int)st->cursor_col + 1);
        } else {
            con_grid_erase_cells(st, r, (int)st->cursor_col, max_cols);
            con_grid_erase_rows(st, r + 1, gb + max_rows - 1);
        }
    } else if (fin == 'K') {
        if (p0 == 2)      con_grid_erase_cells(st, r, 0, max_cols);
        else if (p0 == 1) con_grid_erase_cells(st, r, 0, (int)st->cursor_col + 1);
        else              con_grid_erase_cells(st, r, (int)st->cursor_col, max_cols);
    }
}

static void con_apply_csi(window_t* win, terminal_state_t* st, char fin,
                          uint16_t* p, int np, int priv,
                          int max_cols, int max_rows) {
    int p0 = np > 0 ? p[0] : 0;
    int p1 = np > 1 ? p[1] : 0;
    if (priv && fin != 'h' && fin != 'l') return;
    switch (fin) {
        case 'H': case 'f':
            st->cursor_row = p0 ? (uint32_t)(p0 - 1) : 0;
            st->cursor_col = p1 ? (uint32_t)(p1 - 1) : 0;
            if ((int)st->cursor_row >= max_rows) st->cursor_row = (uint32_t)(max_rows - 1);
            if ((int)st->cursor_col >= max_cols) st->cursor_col = (uint32_t)(max_cols - 1);
            break;
        case 'A': if ((int)st->cursor_row > 0) { int n = p0 ? p0 : 1; st->cursor_row = (st->cursor_row > (uint32_t)n) ? st->cursor_row - n : 0; } break;
        case 'B': { int n = p0 ? p0 : 1; st->cursor_row += n;
                    if ((int)st->cursor_row >= max_rows) st->cursor_row = max_rows - 1; } break;
        case 'C': { int n = p0 ? p0 : 1; st->cursor_col += n;
                    if ((int)st->cursor_col >= max_cols) st->cursor_col = max_cols - 1; } break;
        case 'D': if (st->cursor_col > 0) { int n = p0 ? p0 : 1;
                    st->cursor_col = (st->cursor_col > (uint32_t)n) ? st->cursor_col - n : 0; } break;
        case 'E': { int n = p0 ? p0 : 1; st->cursor_row += n;
                    if ((int)st->cursor_row >= max_rows) st->cursor_row = max_rows - 1;
                    st->cursor_col = 0; } break;
        case 'F': if (st->cursor_row > 0) { int n = p0 ? p0 : 1;
                    st->cursor_row = (st->cursor_row > (uint32_t)n) ? st->cursor_row - n : 0;
                    st->cursor_col = 0; } break;
        case 'G':
            st->cursor_col = p0 ? (uint32_t)(p0 - 1) : 0;
            if ((int)st->cursor_col >= max_cols) st->cursor_col = max_cols - 1;
            break;
        case 'J':
            con_grid_erase_csi(st, 'J', p0, max_cols, max_rows);
            if (p0 == 2 || p0 == 3) {                       // clear screen + home
                win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_BLACK);
                st->cursor_row = 0; st->cursor_col = 0;
            } else if (p0 == 1) {                           // top .. cursor
                win_fill_rect(win, 5, 5, max_cols * 8, (int)st->cursor_row * 10, COLOR_BLACK);
                win_fill_rect(win, 5, 5 + (int)st->cursor_row * 10,
                              (int)st->cursor_col * 8 + 8, 10, COLOR_BLACK);
            } else {                                        // cursor .. end
                con_erase_eol(win, st, max_cols);
                if ((int)st->cursor_row + 1 < max_rows)
                    win_fill_rect(win, 5, 5 + ((int)st->cursor_row + 1) * 10,
                                  max_cols * 8, (max_rows - (int)st->cursor_row - 1) * 10, COLOR_BLACK);
            }
            break;
        case 'K':
            con_grid_erase_csi(st, 'K', p0, max_cols, max_rows);
            if (p0 == 2) {
                win_fill_rect(win, 5, 5 + (int)st->cursor_row * 10, max_cols * 8, 10, COLOR_BLACK);
            } else if (p0 == 1) {
                win_fill_rect(win, 5, 5 + (int)st->cursor_row * 10,
                              (int)st->cursor_col * 8 + 8, 10, COLOR_BLACK);
            } else {
                con_erase_eol(win, st, max_cols);
            }
            break;
        case 's': st->ansi_saved_row = st->cursor_row; st->ansi_saved_col = st->cursor_col; break;
        case 'u': st->cursor_row = st->ansi_saved_row; st->cursor_col = st->ansi_saved_col;
                  if ((int)st->cursor_row >= max_rows) st->cursor_row = max_rows - 1;
                  if ((int)st->cursor_col >= max_cols) st->cursor_col = max_cols - 1;
                  break;
        case 'h': if (priv && (p0 == 1049 || p0 == 1048)) {   // alt screen on â†’ clear+home
                      con_grid_erase_csi(st, 'J', 2, max_cols, max_rows);
                      win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_BLACK);
                      st->cursor_row = 0; st->cursor_col = 0;
                  } break;
        case 'l': if (priv && (p0 == 1049 || p0 == 1048)) {   // alt screen off â†’ clear+home
                      con_grid_erase_csi(st, 'J', 2, max_cols, max_rows);
                      win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_BLACK);
                      st->cursor_row = 0; st->cursor_col = 0;
                  } break;
        default: break;   // 'm' colors, 'r' scroll region, ?25 cursor vis â€” ignored
    }
}

// Feed one byte through the VT100 parser; normal chars draw at the cursor.
static void con_ansi_putc(window_t* win, terminal_state_t* st, char ch,
                          int max_cols, int max_rows, uint32_t color) {
    if (st->ansi_state == 0) {
        if (ch == '\x1b') { st->ansi_state = 1; return; }
    } else if (st->ansi_state == 1) {
        if (ch == '[') { st->ansi_state = 2; st->ansi_np = 0; st->ansi_priv = 0;
                         memset(st->ansi_params, 0, sizeof(st->ansi_params)); }
        else st->ansi_state = 0;
        return;
    } else if (st->ansi_state == 2) {
        if (ch == '?') { st->ansi_priv = 1; return; }
        if (ch >= '0' && ch <= '9') {
            if (st->ansi_np < 8)
                st->ansi_params[st->ansi_np] = (uint16_t)(st->ansi_params[st->ansi_np] * 10 + (ch - '0'));
            return;
        }
        if (ch == ';') { if (st->ansi_np < 7) st->ansi_np++; return; }
        if ((unsigned char)ch >= 0x40 && (unsigned char)ch <= 0x7e) {
            con_apply_csi(win, st, ch, st->ansi_params, st->ansi_np + 1,
                          st->ansi_priv, max_cols, max_rows);
            st->ansi_state = 0;
            return;
        }
        st->ansi_state = 0;   // malformed â€” drop the byte
        return;
    }
    if (ch == '\0' || ch == '\x1b') return;
    if (ch == '\r') { st->cursor_col = 0; return; }
    if (ch == '\b') { if (st->cursor_col > 0) st->cursor_col--; return; }
    if (ch == '\n') { st->cursor_row++; st->cursor_col = 0; }
    else {
        con_grid_put(st, (int)st->cursor_row, (int)st->cursor_col, ch, max_rows);
        char tmp[2] = {ch, '\0'};
        // Blank the cell first: win_draw_string skips spaces entirely, so
        // overwrite-redisplay (readline erase, curses repaint) would leave
        // the previous glyph's pixels visible underneath the new char.
        win_fill_rect(win, (int)st->cursor_col * 8 + 5,
                      (int)st->cursor_row * 10 + 5, 8, 10, COLOR_BLACK);
        win_draw_string(win, (int)st->cursor_col * 8 + 5,
                        (int)st->cursor_row * 10 + 5, tmp, color);
        st->cursor_col++;
        if ((int)st->cursor_col >= max_cols) { st->cursor_row++; st->cursor_col = 0; }
    }
    if ((int)st->cursor_row >= max_rows) {
        con_grid_advance(st);
        con_scroll_up(win, st, max_rows);
    }
}

// Write raw bytes to a console window (newline-aware, scrolls at the bottom).
void console_window_write(window_t* win, const char* buf, uint32_t len) {
    if (!win || !win->data || !buf || !len) return;
    terminal_state_t* st = (terminal_state_t*)win->data;
    st->view_off = 0;   // new output snaps the view to the bottom
    // Derive the cell grid from the actual window size (8x10 px cells, 5px pad).
    int max_cols = (int)((win->allocated_width - 10) / 8);
    int max_rows = (int)((win->allocated_height - 10) / 10);
    if (max_cols < 1 || max_rows < 1) return;
    for (uint32_t i = 0; i < len; i++)
        con_ansi_putc(win, st, buf[i], max_cols, max_rows, COLOR_GREEN);
    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
}

static void console_window_write_legacy_removed(window_t* win, const char* buf, uint32_t len) {
    (void)win; (void)buf; (void)len;
}

// Build "/A/B/LEAF" for a node by walking parents (root's own name is
// skipped â€” paths like "/APPS/X" resolve from the root).
static void node_full_path(fs_node_t* node, char* out, int outsz) {
    char parts[16][FS_MAX_NAME];
    int n = 0;
    fs_node_t* root = fs_get_root();
    for (fs_node_t* p = node; p && p != root && n < 16;
         p = (p->parent >= 0 ? fs_get_node(p->parent) : 0)) {
        int l = util_strlen(p->name);
        if (l > FS_MAX_NAME - 1) l = FS_MAX_NAME - 1;
        memcpy(parts[n], p->name, l);
        parts[n][l] = 0;
        n++;
    }
    int o = 0;
    for (int i = n - 1; i >= 0; i--) {
        int l = util_strlen(parts[i]);
        if (o + l + 2 >= outsz) break;
        out[o++] = '/';
        memcpy(out + o, parts[i], l);
        o += l;
    }
    if (o == 0) out[o++] = '/';
    out[o] = 0;
}

static void launch_script_runtime(fs_node_t* file, const char* runtime_name) {
    fs_node_t* apps = fs_find_child(fs_get_root(), "APPS");
    fs_node_t* runtime = apps ? fs_find_child(apps, runtime_name) : 0;
    if (!runtime || !gemini_exe_is_valid(runtime)) {
        launch_text_editor(file);
        return;
    }

    char path[160];
    node_full_path(file, path, sizeof(path));
    int r = gemini_exe_load_args(runtime, path);
    if (r < 0) {
        launch_confirm_dialog("Failed to launch script runtime");
        return;
    }

    extern process_t* process_find_by_pid(uint32_t);
    process_t* proc = process_find_by_pid((uint32_t)r);
    if (proc) {
        // Scripts from outside the bundled snapshot run without network access.
        if (!(file->permissions & FS_EMBEDDED)) proc->capabilities = 0;
        window_t* cw = launch_console_window(file->name);
        if (cw) {
            proc->console_win = cw;
            console_window_write(cw, "Running ", 8);
            console_window_write(cw, file->name, util_strlen(file->name));
            console_window_write(cw, "\n\n", 2);
        }
    }
}

// A PE32 file is a .NET assembly when data directory entry 14 (COM
// descriptor) in the optional header has a non-zero RVA â€” native PEs
// (winebox/dosbox payloads) always have it zeroed.
static int pe_is_dotnet(fs_node_t* file) {
    if (!file || !file->data || file->size < 0x40) return 0;
    const uint8_t* d = (const uint8_t*)file->data;
    if (d[0] != 'M' || d[1] != 'Z') return 0;
    uint32_t pe = d[0x3C] | (d[0x3D] << 8) | ((uint32_t)d[0x3E] << 16) | ((uint32_t)d[0x3F] << 24);
    if (pe + 0x18 + 0xE0 > file->size) return 0;
    if (d[pe] != 'P' || d[pe+1] != 'E' || d[pe+2] != 0 || d[pe+3] != 0) return 0;
    // COFF header is 20 bytes; optional header follows. Data directories
    // start at +96 within a PE32 optional header; entry 14 at +96+14*8.
    uint32_t dd14 = pe + 4 + 20 + 96 + 14 * 8;
    if (dd14 + 4 > file->size) return 0;
    uint32_t rva = d[dd14] | (d[dd14+1] << 8) | ((uint32_t)d[dd14+2] << 16) | ((uint32_t)d[dd14+3] << 24);
    return rva != 0;
}

static void launch_studio(void) {
    fs_node_t* apps = fs_find_child(fs_get_root(), "APPS");
    fs_node_t* studio = apps ? fs_find_child(apps, "STUDIO.ELF") : 0;
    if (!studio || !(studio->permissions & FS_EMBEDDED) || !gemini_exe_is_valid(studio) ||
        gemini_exe_load(studio) < 0) {
        launch_confirm_dialog("Gemini Studio could not be launched");
        return;
    }
    serial_write_string("DESKTOP: Studio launched\r\n");
}

static void launch_associated_app(fs_node_t* file) {
    if (!file) return;
    if (str_ends_with(file->name, ".PY")) {
        launch_script_runtime(file, "MPY.ELF");
        return;
    }
    if (str_ends_with(file->name, ".LUA")) {
        launch_script_runtime(file, "LUA.ELF");
        return;
    }
    if (str_ends_with(file->name, ".JS")) {
        launch_script_runtime(file, "QJS.ELF");
        return;
    }
    if (str_ends_with(file->name, ".BAS")) {
        launch_script_runtime(file, "BASIC.ELF");
        return;
    }
    // Managed .NET assemblies are PE files too â€” detect them before the
    // generic executable path and run them under the DNA CIL interpreter.
    if (pe_is_dotnet(file)) {
        launch_script_runtime(file, "DNA.ELF");
        return;
    }
    int file_type = fs_get_file_type(file);
    if (file_type == FILE_TYPE_BMP) {
        launch_bmp_viewer(file);
    } else if (file_type == FILE_TYPE_WASM) {
        // Run .WASM through WASM.ELF; give it a console window like exes get.
        fs_node_t* apps = fs_find_child(fs_get_root(), "APPS");
        fs_node_t* wm = apps ? fs_find_child(apps, "WASM.ELF") : 0;
        if (wm && gemini_exe_is_valid(wm)) {
            char path[160];
            node_full_path(file, path, sizeof(path));
            int r = gemini_exe_load_args(wm, path);
            if (r >= 0) {
                extern process_t* process_find_by_pid(uint32_t);
                process_t* proc = process_find_by_pid((uint32_t)r);
                if (proc) {
                    if (!(file->permissions & FS_EMBEDDED)) proc->capabilities = 0;
                    window_t* cw = launch_console_window(file->name);
                    if (cw) {
                        proc->console_win = cw;
                        console_window_write(cw, "Running ", 8);
                        console_window_write(cw, file->name, util_strlen(file->name));
                        console_window_write(cw, "\n\n", 2);
                    }
                }
            } else {
                launch_confirm_dialog("Failed to launch wasm runtime");
            }
        } else {
            launch_text_editor(file);
        }
    } else if (file_type == FILE_TYPE_EXECUTABLE || gemini_exe_is_valid(file)) {
        fs_node_t* apps = fs_find_child(fs_get_root(), "APPS");
        int bundled = (file->permissions & FS_EMBEDDED) && apps && fs_node_under(file, apps);
        uint32_t handle = fs_node_handle(file);
        if (!bundled && approved_launch_handle != handle) {
            window_t* dialog = create_window(250, 150, 300, 180, "App permission");
            if (!dialog) return;
            dialog->type = WINDOW_TYPE_CONFIRM_DIALOG;
            confirm_dialog_state_t* cd = gui_alloc_window_data(dialog, sizeof(*cd));
            if (!cd) { destroy_window(dialog); return; }
            util_memset(cd, 0, sizeof(*cd));
            util_strlcpy(cd->message, "Run with network? ", sizeof(cd->message));
            util_strlcat(cd->message, file->name, 35);
            cd->launch_handle = handle;
            dialog->data = cd;
            gui_request_window_redraw(dialog);
            return;
        }
        int r = gemini_exe_load(file);
        if (r < 0) {
            launch_confirm_dialog("Failed to launch executable");
        } else {
            // Give the app a console window so its stdout is visible.
            extern process_t* process_find_by_pid(uint32_t);
            process_t* proc = process_find_by_pid((uint32_t)r);
            if (proc) {
                if (approved_launch_handle == handle) proc->capabilities |= PROCESS_CAP_NETWORK;
                window_t* cw = launch_console_window(file->name);
                if (cw) {
                    proc->console_win = cw;
                    console_window_write(cw, "Launched ", 9);
                    console_window_write(cw, file->name, util_strlen(file->name));
                    console_window_write(cw, "\n\n", 2);
                }
            }
        }
    } else {
        launch_text_editor(file);
    }
}

static void file_dialog_open_selected(window_t* win, file_dialog_state_t* fd) {
    if (!fd) return;
    fs_node_t* target = 0;
    if (fd->filename[0]) {
        target = fs_find_child(fd->current_dir, fd->filename);
    }
    if (!target) target = file_dialog_selected_node(fd);
    if (!target) return;
    if (target->type == FS_DIRECTORY) {
        file_dialog_navigate_to(win, fd, target);
        return;
    }
    launch_associated_app(target);
    win->visible = 0;
    extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
}

static void file_dialog_save_current(window_t* win, file_dialog_state_t* fd) {
    if (!fd || !fd->current_dir) return;
    const char* name = fd->filename;
    if (!name[0]) {
        fs_node_t* selected = file_dialog_selected_node(fd);
        if (selected) name = selected->name;
    }
    if (!name || !name[0]) return;

    fs_node_t* existing = fs_find_child(fd->current_dir, name);
    if (existing && existing->type == FS_DIRECTORY) return;
    if (existing && !fs_check_permission(existing, FS_PERM_WRITE)) {
        desktop_notify("Save file", "This file is read-only.");
        return;
    }
    if (existing && fd->overwrite_handle != fs_node_handle(existing)) {
        fd->overwrite_handle = fs_node_handle(existing);
        desktop_notify("Save file", "File exists. Press Save again to replace it.");
        gui_request_window_redraw(win);
        return;
    }
    fd->overwrite_handle = 0;

    if (!existing) {
        existing = fs_create_file(fd->current_dir, name, 0);
    } else if (existing->data && existing->allocated_size > 0) {
        util_memset(existing->data, 0, existing->allocated_size);
        existing->size = 0;
        fs_mark_dirty(existing);
    }

    if (existing) {
        fs_sync();
        win->visible = 0;
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

static void launch_delete_confirmation(fs_node_t* node, const char* message) {
    if (!node) return;
    window_t* win = create_window(250, 150, 300, 180, "CONFIRM");
    if (!win) return;
    win->type = WINDOW_TYPE_CONFIRM_DIALOG;
    confirm_dialog_state_t* cd = gui_alloc_window_data(win, sizeof(*cd));
    if (!cd) { destroy_window(win); return; }
    util_memset(cd, 0, sizeof(*cd));
    util_strlcpy(cd->message, message, sizeof(cd->message));
    cd->delete_handle = fs_node_handle(node);
    win->data = cd;
    gui_request_window_redraw(win);
}

void launch_confirm_dialog(const char* message) {
    window_t* win = create_window(250, 150, 300, 180, "CONFIRM");
    if (win) {
        win->type = WINDOW_TYPE_CONFIRM_DIALOG;
        confirm_dialog_state_t* cd = (confirm_dialog_state_t*)gui_alloc_window_data(win, sizeof(confirm_dialog_state_t));
        if (cd) {
            util_memset(cd, 0, sizeof(confirm_dialog_state_t));
            util_strlcpy(cd->message, message, 128);
            cd->result = 0;
            win->data = cd;
        }
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

void launch_properties_dialog(fs_node_t* node) {
    window_t* win = create_window(200, 120, 300, 200, "PROPERTIES");
    if (win) {
        win->type = WINDOW_TYPE_PROPERTIES_DIALOG;
        properties_dialog_state_t* pd = (properties_dialog_state_t*)gui_alloc_window_data(win, sizeof(properties_dialog_state_t));
        if (pd) {
            util_memset(pd, 0, sizeof(properties_dialog_state_t));
            pd->node = node;
            win->data = pd;
        }
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

void editor_input_char(window_t* win, char c) {
    if (!win || !win->data) return;
    editor_state_t* s = (editor_state_t*)win->data;
    
    // Handle search mode
    if (s->search_mode) {
        if (c == '\n' || c == '\x1B') { // Enter or ESC to exit search
            s->search_mode = 0;
            // Clear search display
            win_fill_rect(win, 50, win->height - 30, win->width - 52, 20, COLOR_WHITE);
            return;
        }
        else if (c == '\b') {
            if (s->search_query_len > 0) {
                s->search_query_len--;
                s->search_query[s->search_query_len] = '\0';
                // Redraw search bar
                win_fill_rect(win, 50, win->height - 30, win->width - 52, 20, COLOR_WHITE);
                win_draw_string(win, 55, win->height - 25, "Search: ", COLOR_BLACK);
                win_draw_string(win, 105, win->height - 25, s->search_query, COLOR_BLACK);
                // Perform search
                if (s->search_query_len > 0) {
                    int found_pos = -1;
                    for (int i = s->search_result_pos + 1; i < s->buffer_len - s->search_query_len + 1; i++) {
                        int match = 1;
                        for (int j = 0; j < s->search_query_len; j++) {
                            if (s->buffer[i + j] != s->search_query[j]) {
                                match = 0;
                                break;
                            }
                        }
                        if (match) {
                            found_pos = i;
                            break;
                        }
                    }
                    if (found_pos >= 0) {
                        s->search_result_pos = found_pos;
                        // Highlight the match (simple visual feedback)
                        char status[64];
                        util_strlcpy(status, "Found at position ", sizeof(status));
                        char pos_str[16];
                        util_itoa(found_pos, pos_str, 16);
                        util_strlcat(status, pos_str, sizeof(status));
                        win_draw_string(win, 55, win->height - 15, status, COLOR_GREEN);
                    } else {
                        s->search_result_pos = -1;
                        win_draw_string(win, 55, win->height - 15, "Not found", COLOR_RED);
                    }
                }
            }
            return;
        }
        else if (s->search_query_len < 127) {
            s->search_query[s->search_query_len++] = c;
            s->search_query[s->search_query_len] = '\0';
            // Redraw search bar
            win_fill_rect(win, 50, win->height - 30, win->width - 52, 20, COLOR_WHITE);
            win_draw_string(win, 55, win->height - 25, "Search: ", COLOR_BLACK);
            win_draw_string(win, 105, win->height - 25, s->search_query, COLOR_BLACK);
            // Perform search
            int found_pos = -1;
            for (int i = 0; i < s->buffer_len - s->search_query_len + 1; i++) {
                int match = 1;
                for (int j = 0; j < s->search_query_len; j++) {
                    if (s->buffer[i + j] != s->search_query[j]) {
                        match = 0;
                        break;
                    }
                }
                if (match) {
                    found_pos = i;
                    break;
                }
            }
            if (found_pos >= 0) {
                s->search_result_pos = found_pos;
                char status[64];
                util_strlcpy(status, "Found at position ", sizeof(status));
                char pos_str[16];
                util_itoa(found_pos, pos_str, 16);
                util_strlcat(status, pos_str, sizeof(status));
                win_draw_string(win, 55, win->height - 15, status, COLOR_GREEN);
            } else {
                s->search_result_pos = -1;
                win_draw_string(win, 55, win->height - 15, "Not found", COLOR_RED);
            }
            return;
        }
        return;
    }
    
    // Handle keyboard shortcuts for clipboard and undo/redo
    if (c == 0x03) { // Ctrl+C - Copy
        extern void clipboard_copy(const char* text, uint32_t len);
        if (s->buffer_len > 0) {
            clipboard_copy(s->buffer, s->buffer_len);
        }
        return;
    }
    else if (c == 0x16) { // Ctrl+V - Paste
        // Save state for undo before pasting
        if (s->undo_count < 10) {
            for (int i = 0; i < s->buffer_len && i < 4095; i++) {
                s->undo_stack[s->undo_pos][i] = s->buffer[i];
            }
            s->undo_len[s->undo_pos] = s->buffer_len;
            s->undo_pos = (s->undo_pos + 1) % 10;
            s->undo_count++;
            // Clear redo stack on new action
            s->redo_count = 0;
            s->redo_pos = 0;
        }
        
        extern void clipboard_paste(char* buffer, uint32_t max_len);
        extern uint32_t clipboard_get_size(void);
        uint32_t clip_size = clipboard_get_size();
        if (clip_size > 0 && s->buffer_len + clip_size < 4095) {
            clipboard_paste(s->buffer + s->buffer_len, 4095 - s->buffer_len);
            uint32_t pasted_len = clipboard_get_size();
            if (s->buffer_len + pasted_len < 4095) {
                // Draw pasted text
                for (uint32_t i = 0; i < pasted_len; i++) {
                    char ch = s->buffer[s->buffer_len + i];
                    if (ch == '\n') {
                        s->cursor_row++;
                        s->cursor_col = 0;
                    } else if (ch >= 32 && ch <= 126) {
                        char tmp[2] = {ch, '\0'};
                        win_draw_string(win, s->cursor_col*8+50, s->cursor_row*10+40, tmp, COLOR_BLACK);
                        s->cursor_col++;
                    }
                }
                s->buffer_len += pasted_len;
            }
        }
        return;
    }
    else if (c == 0x18) { // Ctrl+X - Cut (copy and clear)
        // Save state for undo before cutting
        if (s->undo_count < 10) {
            for (int i = 0; i < s->buffer_len && i < 4095; i++) {
                s->undo_stack[s->undo_pos][i] = s->buffer[i];
            }
            s->undo_len[s->undo_pos] = s->buffer_len;
            s->undo_pos = (s->undo_pos + 1) % 10;
            s->undo_count++;
            s->redo_count = 0;
            s->redo_pos = 0;
        }
        
        extern void clipboard_copy(const char* text, uint32_t len);
        if (s->buffer_len > 0) {
            clipboard_copy(s->buffer, s->buffer_len);
            s->buffer_len = 0;
            s->cursor_row = 0;
            s->cursor_col = 0;
            // Clear editor display
            win_fill_rect(win, 50, 40, win->width - 52, win->height - 42, COLOR_WHITE);
        }
        return;
    }
    else if (c == 0x1A) { // Ctrl+Z - Undo
        if (s->undo_count > 0) {
            // Save current state to redo stack
            if (s->redo_count < 10) {
                for (int i = 0; i < s->buffer_len && i < 4095; i++) {
                    s->redo_stack[s->redo_pos][i] = s->buffer[i];
                }
                s->redo_len[s->redo_pos] = s->buffer_len;
                s->redo_pos = (s->redo_pos + 1) % 10;
                s->redo_count++;
            }
            
            // Restore from undo stack
            s->undo_pos = (s->undo_pos - 1 + 10) % 10;
            s->undo_count--;
            int prev_len = s->undo_len[s->undo_pos];
            s->buffer_len = prev_len;
            for (int i = 0; i < prev_len && i < 4095; i++) {
                s->buffer[i] = s->undo_stack[s->undo_pos][i];
            }
            // Redraw editor
            win_fill_rect(win, 50, 40, win->width - 52, win->height - 42, COLOR_WHITE);
            s->cursor_row = 0;
            s->cursor_col = 0;
            for (int i = 0; i < prev_len; i++) {
                char ch = s->buffer[i];
                if (ch == '\n') {
                    s->cursor_row++;
                    s->cursor_col = 0;
                } else if (ch >= 32 && ch <= 126) {
                    char tmp[2] = {ch, '\0'};
                    win_draw_string(win, s->cursor_col*8+50, s->cursor_row*10+40, tmp, COLOR_BLACK);
                    s->cursor_col++;
                }
            }
        }
        return;
    }
    else if (c == 0x19) { // Ctrl+Y - Redo
        if (s->redo_count > 0) {
            // Save current state to undo stack
            if (s->undo_count < 10) {
                for (int i = 0; i < s->buffer_len && i < 4095; i++) {
                    s->undo_stack[s->undo_pos][i] = s->buffer[i];
                }
                s->undo_len[s->undo_pos] = s->buffer_len;
                s->undo_pos = (s->undo_pos + 1) % 10;
                s->undo_count++;
            }
            
            // Restore from redo stack
            s->redo_pos = (s->redo_pos - 1 + 10) % 10;
            s->redo_count--;
            int next_len = s->redo_len[s->redo_pos];
            s->buffer_len = next_len;
            for (int i = 0; i < next_len && i < 4095; i++) {
                s->buffer[i] = s->redo_stack[s->redo_pos][i];
            }
            // Redraw editor
            win_fill_rect(win, 50, 40, win->width - 52, win->height - 42, COLOR_WHITE);
            s->cursor_row = 0;
            s->cursor_col = 0;
            for (int i = 0; i < next_len; i++) {
                char ch = s->buffer[i];
                if (ch == '\n') {
                    s->cursor_row++;
                    s->cursor_col = 0;
                } else if (ch >= 32 && ch <= 126) {
                    char tmp[2] = {ch, '\0'};
                    win_draw_string(win, s->cursor_col*8+50, s->cursor_row*10+40, tmp, COLOR_BLACK);
                    s->cursor_col++;
                }
            }
        }
        return;
    }
    else if (c == 0x06) { // Ctrl+F - Search
        s->search_mode = 1;
        s->search_query_len = 0;
        s->search_query[0] = '\0';
        s->search_result_pos = -1;
        // Draw search bar
        win_fill_rect(win, 50, win->height - 30, win->width - 52, 20, COLOR_WHITE);
        win_draw_string(win, 55, win->height - 25, "Search: ", COLOR_BLACK);
        return;
    }
    
    // Save state for undo before each character (except for control chars)
    if (c != '\b' && c != '\n' && s->undo_count < 10) {
        for (int i = 0; i < s->buffer_len && i < 4095; i++) {
            s->undo_stack[s->undo_pos][i] = s->buffer[i];
        }
        s->undo_len[s->undo_pos] = s->buffer_len;
        s->undo_pos = (s->undo_pos + 1) % 10;
        s->undo_count++;
        s->redo_count = 0;
        s->redo_pos = 0;
    }
    
    if (c == '\n') { s->cursor_row++; s->cursor_col = 0; }
    else if (c == '\b') { 
        // Save state for undo before backspace
        if (s->undo_count < 10) {
            for (int i = 0; i < s->buffer_len && i < 4095; i++) {
                s->undo_stack[s->undo_pos][i] = s->buffer[i];
            }
            s->undo_len[s->undo_pos] = s->buffer_len;
            s->undo_pos = (s->undo_pos + 1) % 10;
            s->undo_count++;
            s->redo_count = 0;
            s->redo_pos = 0;
        }
        if (s->buffer_len > 0) {
            s->buffer_len--;
            if (s->cursor_col > 0) s->cursor_col--;
            else if (s->cursor_row > 0) {
                s->cursor_row--;
                s->cursor_col = 0;
            }
            win_fill_rect(win, s->cursor_col * 8 + 50, s->cursor_row * 10 + 40, 8, 10, 0xFFFFFF);
        }
    }
    else if (s->buffer_len < 4095) {
        s->buffer[s->buffer_len++] = c;
        char tmp[2] = {c, '\0'}; 
        // Direct call instead of migration syscall to bypass freezes
        // Offset by 50 pixels for line number column
        win_draw_string(win, s->cursor_col*8+50, s->cursor_row*10+40, tmp, COLOR_BLACK);
        s->cursor_col++;
    }
}

static void editor_autosave(window_t* win) {
    if (!win || !win->data) return;
    editor_state_t* s = (editor_state_t*)win->data;
    
    if (!s->autosave_enabled) return;
    
    // Check if it's time to autosave
    if (timer_ticks - s->last_save_ticks < s->autosave_interval) return;
    
    // Perform autosave
    fs_node_t* root = fs_get_root();
    if (!root) return;
    
    fs_node_t* autosave_file = fs_find_child(root, s->autosave_filename);
    if (!autosave_file) {
        autosave_file = fs_create_file(root, s->autosave_filename, 4096);
    }
    
    if (autosave_file && autosave_file->data) {
        util_memset(autosave_file->data, 0, autosave_file->allocated_size);
        for (int i = 0; i < s->buffer_len && i < 4095; i++) {
            autosave_file->data[i] = s->buffer[i];
        }
        autosave_file->size = s->buffer_len;
        fs_mark_dirty(autosave_file);
        fs_sync();
    }
    
    s->last_save_ticks = timer_ticks;
}

// Public function to check autosave for all editor windows
void process_autosave(void) {
    for (int i = 0; i < window_count; i++) {
        if (windows[i]->visible) {
            if (windows[i]->type == WINDOW_TYPE_EDITOR) {
                editor_autosave(windows[i]);
            } else if (windows[i]->type == WINDOW_TYPE_NOTEPAD) {
                notepad_state_t* np = (notepad_state_t*)windows[i]->data;
                if (np && np->autosave_enabled && (timer_ticks - np->last_save_ticks >= np->autosave_interval)) {
                    // Perform autosave
                    fs_node_t* root = fs_get_root();
                    if (root) {
                        fs_node_t* autosave_file = fs_find_child(root, np->autosave_filename);
                        if (!autosave_file) {
                            autosave_file = fs_create_file(root, np->autosave_filename, 4096);
                        }
                        if (autosave_file && autosave_file->data) {
                            util_memset(autosave_file->data, 0, autosave_file->allocated_size);
                            for (int j = 0; j < np->buffer_len && j < 4095; j++) {
                                autosave_file->data[j] = np->buffer[j];
                            }
                            autosave_file->size = np->buffer_len;
                            fs_mark_dirty(autosave_file);
                            fs_sync();
                        }
                    }
                    np->last_save_ticks = timer_ticks;
                }
            }
        }
    }
}

void launch_text_editor(fs_node_t* file) {
    window_t* win = create_window(200, 100, 450, 300, "EDITOR");
    if (win) {
        win->type = WINDOW_TYPE_EDITOR; win_fill_rect(win, 0, 0, 448, 278, COLOR_WHITE);
        editor_state_t* s = (editor_state_t*)gui_alloc_window_data(win, sizeof(editor_state_t));
        if (!s) { destroy_window(win); return; }

        // Initialize autosave fields
        s->autosave_enabled = 1;
        s->last_save_ticks = timer_ticks;
        s->autosave_interval = 500; // Autosave every 500 ticks (~5 seconds)
        util_memset(s->autosave_filename, 0, sizeof(s->autosave_filename));
        
        // Initialize undo/redo state
        s->undo_pos = 0;
        s->undo_count = 0;
        s->redo_pos = 0;
        s->redo_count = 0;
        util_memset(s->undo_stack, 0, sizeof(s->undo_stack));
        util_memset(s->undo_len, 0, sizeof(s->undo_len));
        util_memset(s->redo_stack, 0, sizeof(s->redo_stack));
        util_memset(s->redo_len, 0, sizeof(s->redo_len));
        
        // Initialize search state
        s->search_mode = 0;
        s->search_query_len = 0;
        s->search_query[0] = '\0';
        s->search_result_pos = -1;
        
        if (file && file->data) {
            int len = (file->size < 4095) ? file->size : 4095;
            for (int i = 0; i < len; i++) s->buffer[i] = file->data[i];
            s->buffer_len = len;
            s->file = file;
            // Set autosave filename based on original filename
            util_strlcpy(s->autosave_filename, file->name, sizeof(s->autosave_filename));
            util_strlcat(s->autosave_filename, ".autosave", sizeof(s->autosave_filename));
            // Draw initial content with line numbers
            int line_num = 1;
            char num_str[8];
            uint32_t y = 40;
            util_itoa(line_num, num_str, 8);
            win_fill_rect(win, 0, 30, 40, 248, 0xE0E0E0);
            win_draw_string(win, 5, y, num_str, COLOR_GRAY);
            win_draw_string(win, 50, y, (char*)file->data, COLOR_BLACK);
            // Count newlines for line numbers (simplified)
            for (int i = 0; i < len; i++) {
                if (file->data[i] == '\n') {
                    line_num++;
                    y += 12;
                    if (line_num <= 20) {
                        util_itoa(line_num, num_str, 8);
                        win_draw_string(win, 5, y, num_str, COLOR_GRAY);
                    }
                }
            }
        } else {
            // No file opened, create default autosave filename
            util_strlcpy(s->autosave_filename, "untitled.autosave", sizeof(s->autosave_filename));
        }
        // Draw SAVE button
        win_fill_rect(win, win->allocated_width - 70, 2, 60, 16, 0xAAAAAA);
        win_draw_string(win, win->allocated_width - 66, 4, "SAVE", COLOR_BLACK);
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

void launch_bmp_viewer(fs_node_t* file) {
    if (!file || !file->data) return;
    uint8_t* d = file->data;
    if (file->allocated_size < 54 || d[0] != 'B' || d[1] != 'M') {
        window_t* win = create_window(120, 120, 300, 200, "BMP VIEWER");
        if (win) {
            win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_WHITE);
            win_draw_string(win, 10, 10, "Not a BMP file", COLOR_RED);
            extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
        }
        return;
    }

    uint32_t bfOff = (uint32_t)d[10] | ((uint32_t)d[11] << 8) | ((uint32_t)d[12] << 16) | ((uint32_t)d[13] << 24);
    uint32_t biSize = (uint32_t)d[14] | ((uint32_t)d[15] << 8) | ((uint32_t)d[16] << 16) | ((uint32_t)d[17] << 24);
    int32_t w = (int32_t)d[18] | ((int32_t)d[19] << 8) | ((int32_t)d[20] << 16) | ((int32_t)d[21] << 24);
    int32_t h = (int32_t)d[22] | ((int32_t)d[23] << 8) | ((int32_t)d[24] << 16) | ((int32_t)d[25] << 24);
    uint16_t bpp = (uint16_t)d[28] | ((uint16_t)d[29] << 8);

    if (w <= 0 || h == 0) return;
    int abs_h = (h > 0) ? h : -h;
    // Malformed-header checks: only uncompressed 24/32bpp, and the pixel array
    // (offset + height*row_stride) must fit inside the loaded file buffer.
    if (bpp != 24 && bpp != 32) return;
    uint32_t row_bytes_check = (((uint32_t)bpp * (uint32_t)w + 31) / 32) * 4;
    if (bfOff > file->allocated_size || row_bytes_check == 0 ||
        (uint32_t)abs_h > (file->allocated_size - bfOff) / row_bytes_check) return;

    // Create a window sized to the image (clamped)
    uint32_t win_w = (uint32_t)w + 20; if (win_w > get_screen_width()) win_w = get_screen_width();
    uint32_t win_h = (uint32_t)abs_h + TITLE_BAR_HEIGHT + 20; if (win_h > get_screen_height()) win_h = get_screen_height();
    window_t* win = create_window(100, 80, win_w, win_h, "BMP VIEWER");
    if (!win) return;
    win->type = WINDOW_TYPE_GENERIC;
    // Allocate viewer state (one page is fine)
    bmp_viewer_state_t* vs = (bmp_viewer_state_t*)gui_alloc_window_data(win, sizeof(bmp_viewer_state_t));
    if (!vs) { destroy_window(win); return; }
    memset(vs, 0, 4096);
    vs->file = file;
    vs->width = w; vs->height = abs_h; vs->bpp = bpp;
    vs->pixel_offset = bfOff;
    int row_bytes = ((bpp * w + 31) / 32) * 4;
    vs->row_bytes = row_bytes;
    win->data = vs;
    win->on_resize = bmp_viewer_on_resize;

    // Initial render into the window buffer
    bmp_viewer_on_resize(win);
}

void terminal_print(window_t* win, const char* s) {
    if (!win || !win->data) return;
    terminal_state_t* st = (terminal_state_t*)win->data;
    st->view_off = 0;   // new output snaps the view to the bottom
    // Same cell grid / scroll as console_window_write â€” without it output past
    // ~30 rows drew outside the window and the terminal silently went dead.
    int max_cols = (int)((win->allocated_width - 10) / 8);
    int max_rows = (int)((win->allocated_height - 10) / 10);
    if (max_cols < 1 || max_rows < 1) return;
    if (max_cols > TERM_MAX_COLS) max_cols = TERM_MAX_COLS;
    if (max_rows > TERM_MAX_ROWS) max_rows = TERM_MAX_ROWS;
    while (*s) {
        con_ansi_putc(win, st, *s, max_cols, max_rows, COLOR_WHITE);
        s++;
    }
}

static void terminal_redraw_current_line(window_t* win, terminal_state_t* st) {
    if (!win || !st) return;
    uint32_t line_y = st->cursor_row * 10 + 5;
    win_fill_rect(win, 0, line_y, win->width - 2, 10, COLOR_BLACK);
    st->cursor_col = 0;
    win_draw_string(win, 5, line_y, "> ", COLOR_GREEN);
    st->cursor_col = 2;
    for (int i = 0; i < st->input_len; i++) {
        char tmp[2] = {st->input_buffer[i], '\0'};
        win_draw_string(win, st->cursor_col * 8 + 5, line_y, tmp, COLOR_GREEN);
        st->cursor_col++;
    }
}

static void terminal_push_history(terminal_state_t* st) {
    if (!st || st->input_len <= 0) return;
    st->input_buffer[st->input_len] = '\0';
    if (st->history_count > 0 && util_strcmp(st->history[st->history_count - 1], st->input_buffer) == 0) {
        st->history_pos = st->history_count;
        return;
    }
    if (st->history_count < 16) {
        util_strlcpy(st->history[st->history_count], st->input_buffer, 128);
        st->history_count++;
    } else {
        for (int i = 1; i < 16; i++) {
            util_strlcpy(st->history[i - 1], st->history[i], 128);
        }
        util_strlcpy(st->history[15], st->input_buffer, 128);
    }
    st->history_pos = st->history_count;
}

// Execute a terminal command from a string
// Returns 1 if command was executed, 0 if unknown command
static int terminal_execute_command(window_t* win, terminal_state_t* st, const char* cmd) {
    if (!win || !st || !cmd) return 0;
    
    // Copy command to input buffer
    int len = 0;
    while (cmd[len] && len < 127) {
        st->input_buffer[len] = cmd[len];
        len++;
    }
    st->input_buffer[len] = '\0';
    st->input_len = len;
    
    if (util_strcmp(st->input_buffer, "help") == 0) {
        terminal_print(win, "Available commands:\n");
        terminal_print(win, "  help     - Show this help\n");
        terminal_print(win, "  cls      - Clear screen\n");
        terminal_print(win, "  exit     - Close terminal\n");
        terminal_print(win, "  exportfs - Export filesystem to serial\n");
        terminal_print(win, "  draw     - Create BMP image\n");
        terminal_print(win, "  ls       - List directory contents\n");
        terminal_print(win, "  cd <dir> - Change directory\n");
        terminal_print(win, "  mkdir    - Create directory\n");
        terminal_print(win, "  touch    - Create empty file\n");
        terminal_print(win, "  cat      - Display file contents\n");
        terminal_print(win, "  echo     - Display text\n");
        terminal_print(win, "  ps       - Show running processes\n");
        terminal_print(win, "  kill     - Terminate process\n");
        terminal_print(win, "  sleep    - Sleep for N ticks\n");
        terminal_print(win, "  time     - Show current time\n");
        terminal_print(win, "  mem      - Show memory info\n");
        terminal_print(win, "  settings - Open settings\n");
        terminal_print(win, "  log      - Open kernel log\n");
        terminal_print(win, "  savecfg  - Save settings\n");
        terminal_print(win, "  run <file>- Run batch file or .GEXE app\n");
        terminal_print(win, "  ping <ip> - Ping host\n");
        terminal_print(win, "  fetch <url> - HTTP GET\n");
        terminal_print(win, "  install <url|pkg> [name] - Download app to /APPS\n");
        terminal_print(win, "  pkgs      - List packages from the repo index\n");
        terminal_print(win, "  repo [url]- Show/set the package repo base URL\n");
        terminal_print(win, "  browse    - Open browser\n");
        return 1;
    }
    else if (util_strcmp(st->input_buffer, "cls") == 0) { 
        win_fill_rect(win, 0, 0, win->width-2, win->height-TITLE_BAR_HEIGHT-2, COLOR_BLACK);
        st->cursor_row = 0; st->cursor_col = 0; 
        win_fill_rect(win, 0, 0, win->width-2, 12, COLOR_BLACK);
        return 1;
    }
    else if (util_strcmp(st->input_buffer, "exit") == 0) {
        void destroy_window(window_t*);
        destroy_window(win);
        return 1;
    }
    else if (util_strcmp(st->input_buffer, "exportfs") == 0) {
        fs_export_serial(); terminal_print(win, "FS exported to serial\n");
        return 1;
    }
    else if (util_strcmp(st->input_buffer, "settings") == 0) {
        launch_settings();
        return 1;
    }
    else if (util_strcmp(st->input_buffer, "log") == 0) {
        launch_log_viewer();
        return 1;
    }
    else if (util_strcmp(st->input_buffer, "savecfg") == 0) {
        settings_save();
        terminal_print(win, "Settings saved\n");
        return 1;
    }
    else if (util_strcmp(st->input_buffer, "ls") == 0) {
        fs_node_t* current_dir = st->current_dir ? st->current_dir : fs_get_root();
        fs_node_t* children[FS_MAX_CHILDREN];
        int count = fs_list_dir(current_dir, children, FS_MAX_CHILDREN);
        for (int i = 0; i < count; i++) {
            if (children[i]->type == FS_DIRECTORY) {
                terminal_print(win, "[DIR]  ");
            } else {
                terminal_print(win, "[FILE] ");
            }
            terminal_print(win, children[i]->name);
            terminal_print(win, "\n");
        }
        return 1;
    }
    else if (util_strncmp(st->input_buffer, "cd ", 3) == 0) {
        char* target = st->input_buffer + 3;
        if (util_strcmp(target, "/") == 0 || util_strcmp(target, "\\") == 0) {
            st->current_dir = fs_get_root();
            terminal_print(win, "Changed to root\n");
        } else if (util_strcmp(target, "..") == 0) {
            if (st->current_dir && st->current_dir->parent >= 0) {
                st->current_dir = fs_get_node(st->current_dir->parent);
            }
            terminal_print(win, "Changed directory\n");
        } else {
            fs_node_t* next = st->current_dir ? fs_find_child(st->current_dir, target) : fs_find_child(fs_get_root(), target);
            if (next && next->type == FS_DIRECTORY) {
                st->current_dir = next;
                terminal_print(win, "Changed directory\n");
            } else {
                terminal_print(win, "Directory not found\n");
            }
        }
        return 1;
    }
    else if (util_strncmp(st->input_buffer, "mkdir ", 6) == 0) {
        char* dirname = st->input_buffer + 6;
        fs_node_t* dir_parent = st->current_dir ? st->current_dir : fs_get_root();
        if (fs_create_dir(dir_parent, dirname)) {
            terminal_print(win, "Directory created\n");
            fs_sync();
        } else {
            terminal_print(win, "Failed to create directory\n");
        }
        return 1;
    }
    else if (util_strncmp(st->input_buffer, "touch ", 6) == 0) {
        char* filename = st->input_buffer + 6;
        fs_node_t* dir_parent = st->current_dir ? st->current_dir : fs_get_root();
        if (fs_create_file(dir_parent, filename, 0)) {
            terminal_print(win, "File created\n");
            fs_sync();
        } else {
            terminal_print(win, "Failed to create file\n");
        }
        return 1;
    }
    else if (util_strncmp(st->input_buffer, "cat ", 4) == 0) {
        char* filename = st->input_buffer + 4;
        fs_node_t* dir_parent = st->current_dir ? st->current_dir : fs_get_root();
        fs_node_t* file = fs_find_child(dir_parent, filename);
        if (file && file->type == FS_FILE) {
            if (file->data && file->size > 0) {
                uint32_t display_size = (file->size > 256) ? 256 : file->size;
                for (uint32_t i = 0; i < display_size; i++) {
                    char c = file->data[i];
                    if (c == '\0') break;
                    if (c == '\n') {
                        terminal_print(win, "\n");
                    } else if (c >= 32 && c <= 126) {
                        char tmp[2] = {c, '\0'};
                        terminal_print(win, tmp);
                    } else {
                        terminal_print(win, ".");
                    }
                }
                terminal_print(win, "\n");
            } else {
                terminal_print(win, "File is empty\n");
            }
        } else {
            terminal_print(win, "File not found\n");
        }
        return 1;
    }
    else if (util_strncmp(st->input_buffer, "echo ", 5) == 0) {
        terminal_print(win, st->input_buffer + 5);
        terminal_print(win, "\n");
        return 1;
    }
    else if (util_strcmp(st->input_buffer, "ps") == 0) {
        terminal_print(win, "PID  NAME           STATE\n");
        terminal_print(win, "---  -------------  ------\n");
        const process_t* table = process_get_table();
        int count = process_get_table_count();
        for (int i = 0; i < count; i++) {
            if (table[i].pid == 0 && table[i].state == PROCESS_STATE_TERMINATED) continue;
            char pid_str[8];
            util_itoa((int)table[i].pid, pid_str, 8);
            terminal_print(win, pid_str);
            terminal_print(win, "    ");
            terminal_print(win, table[i].name);
            terminal_print(win, "  ");
            if (table[i].state == PROCESS_STATE_RUNNING) terminal_print(win, "RUNNING\n");
            else if (table[i].state == PROCESS_STATE_READY) terminal_print(win, "READY\n");
            else if (table[i].state == PROCESS_STATE_BLOCKED) terminal_print(win, "BLOCKED\n");
            else terminal_print(win, "TERMINATED\n");
        }
        return 1;
    }
    else if (util_strncmp(st->input_buffer, "kill ", 5) == 0) {
        uint32_t pid = (uint32_t)util_atoi(st->input_buffer + 5);
        if (pid > 0) {
            process_terminate(pid);
            terminal_print(win, "Process terminated\n");
        } else {
            terminal_print(win, "Usage: kill <pid>\n");
        }
        return 1;
    }
    else if (util_strncmp(st->input_buffer, "sleep ", 6) == 0) {
        char* time_str = st->input_buffer + 6;
        uint32_t ticks = 0;
        for (int i = 0; time_str[i] >= '0' && time_str[i] <= '9'; i++) {
            ticks = ticks * 10 + (time_str[i] - '0');
        }
        if (ticks > 0) {
            terminal_print(win, "Sleeping...\n");
            process_sleep(ticks);
            terminal_print(win, "Woke up\n");
        } else {
            terminal_print(win, "Usage: sleep <ticks>\n");
        }
        return 1;
    }
    else if (util_strcmp(st->input_buffer, "time") == 0) {
        terminal_print(win, "Current time: ");
        terminal_print(win, get_system_time());
        terminal_print(win, "\n");
        return 1;
    }
    else if (util_strcmp(st->input_buffer, "mem") == 0) {
        terminal_print(win, "Memory usage:\n");
        terminal_print(win, "  Total: 128MB\n");
        terminal_print(win, "  Available: ~100MB\n");
        terminal_print(win, "  Used by kernel: ~28MB\n");
        return 1;
    }
    else if (util_strcmp(st->input_buffer, "browse") == 0) {
        launch_browser();
        return 1;
    }
    else if (util_strncmp(st->input_buffer, "ping ", 5) == 0) {
        uint32_t ip = 0;
        if (network_parse_ip(st->input_buffer + 5, &ip)) {
            if (network_ping(ip) == 0) terminal_print(win, "Pinging...\n");
            else terminal_print(win, "Ping already in progress or network offline.\n");
        } else {
            terminal_print(win, "Bad IP address\n");
        }
        return 1;
    }
    else if (util_strncmp(st->input_buffer, "fetch ", 6) == 0) {
        const char* url = st->input_buffer + 6;
        terminal_print(win, "Fetching ");
        terminal_print(win, url);
        terminal_print(win, "\n");
        http_fetch(url, NULL, NULL);
        return 1;
    }
    else if (util_strncmp(st->input_buffer, "install ", 8) == 0) {
        // install <url> [name] â€” download a .GEXE into /APPS
        char url[256]; char name[48];
        url[0] = 0; name[0] = 0;
        int pos = 8;
        while (pos < st->input_len && st->input_buffer[pos] == ' ') pos++;
        int ui = 0;
        while (pos < st->input_len && st->input_buffer[pos] != ' ' && ui < 255)
            url[ui++] = st->input_buffer[pos++];
        url[ui] = 0;
        while (pos < st->input_len && st->input_buffer[pos] == ' ') pos++;
        int ni = 0;
        while (pos < st->input_len && st->input_buffer[pos] != ' ' && ni < 47)
            name[ni++] = st->input_buffer[pos++];
        name[ni] = 0;

        if (!url[0]) {
            terminal_print(win, "Usage: install <url|pkg> [name]\n");
        } else {
            extern int app_install_from_url(const char*, const char*, window_t*);
            extern int app_install_pkg(const char*, window_t*);
            // A URL installs directly; anything else is a package name
            // resolved through the repo index.
            int is_url = util_strncmp(url, "http://", 7) == 0 ||
                         util_strncmp(url, "https://", 8) == 0;
            int r = is_url
                  ? app_install_from_url(url, name[0] ? name : 0, win)
                  : app_install_pkg(url, win);
            if (r == 0) {
                terminal_print(win, "Downloading ");
                terminal_print(win, url);
                terminal_print(win, " ...\n");
            } else if (r == -2) {
                terminal_print(win, "Another install is in progress\n");
            } else if (r == -3) {
                terminal_print(win, "Network not ready\n");
            } else {
                terminal_print(win, "Install failed to start\n");
            }
        }
        return 1;
    }
    else if (util_strcmp(st->input_buffer, "pkgs") == 0) {
        // pkgs â€” print the repo index catalog (name â€” description).
        extern int app_pkg_list(window_t*);
        int r = app_pkg_list(win);
        if (r == 0) terminal_print(win, "Fetching package index ...\n");
        else if (r == -2) terminal_print(win, "Another install is in progress\n");
        else if (r == -3) terminal_print(win, "Network not ready\n");
        else terminal_print(win, "Index fetch failed to start\n");
        return 1;
    }
    else if (util_strncmp(st->input_buffer, "repo", 4) == 0 &&
             (st->input_len == 4 || st->input_buffer[4] == ' ')) {
        // repo [url] â€” show or set the package repo base URL.
        extern const char* app_get_repo(void);
        extern int app_set_repo(const char*);
        int pos = 4;
        while (pos < st->input_len && st->input_buffer[pos] == ' ') pos++;
        if (pos >= st->input_len) {
            terminal_print(win, "repo = ");
            terminal_print(win, app_get_repo());
            terminal_print(win, "\n");
        } else if (app_set_repo(st->input_buffer + pos) == 0) {
            terminal_print(win, "repo set\n");
        } else {
            terminal_print(win, "bad repo url (https, or http to private host)\n");
        }
        return 1;
    }
    else if (st->input_len >= 4 && st->input_buffer[0] == 'd' && st->input_buffer[1] == 'r' && st->input_buffer[2] == 'a' && st->input_buffer[3] == 'w') {
        int pos = 4; while (pos < st->input_len && st->input_buffer[pos] == ' ') pos++;
        if (pos >= st->input_len) {
            terminal_print(win, "Usage: draw <name>\n");
        } else {
            char arg[16]; int ai = 0;
            while (pos < st->input_len && st->input_buffer[pos] != ' ' && ai < 12) arg[ai++] = st->input_buffer[pos++];
            arg[ai] = '\0';

            char fname[16]; int fi = 0; int hasdot = 0;
            for (int k = 0; k < ai && fi < 12; k++) { char ch = arg[k]; if (ch >= 'a' && ch <= 'z') ch = ch - 'a' + 'A'; if (ch == '.') hasdot = 1; fname[fi++] = ch; }
            if (!hasdot) { fname[fi++] = '.'; fname[fi++] = 'B'; fname[fi++] = 'M'; fname[fi++] = 'P'; }
            fname[fi] = '\0';

            fs_node_t* root = fs_get_root();
            fs_node_t* img = fs_find_child(root, fname);
            if (img && img->type == FS_FILE && img->data && img->size > 0) {
                terminal_print(win, "Image found: ");
                terminal_print(win, fname);
                terminal_print(win, "\n");
            } else {
                terminal_print(win, "Image not found: ");
                terminal_print(win, fname);
                terminal_print(win, "\n");
            }
        }
        return 1;
    }
    
    return 0; // Unknown command
}

static void terminal_set_input(window_t* win, terminal_state_t* st, const char* text) {
    if (!win || !st || !text) return;
    int len = 0;
    while (text[len] && len < 127) {
        st->input_buffer[len] = text[len];
        len++;
    }
    st->input_buffer[len] = '\0';
    st->input_len = len;
    terminal_redraw_current_line(win, st);
}

void terminal_input_char(window_t* win, char c) {
    if (!win || !win->data) return;
    terminal_state_t* st = (terminal_state_t*)win->data;

    if (c == 0x03) { // Ctrl+C
        if (st->input_len > 0) {
            clipboard_copy(st->input_buffer, (uint32_t)st->input_len);
        }
        return;
    }

    if (c == 0x16) { // Ctrl+V
        uint32_t clip_size = clipboard_get_size();
        if (clip_size > 0) {
            uint32_t remaining = (st->input_len < 127) ? (127 - (uint32_t)st->input_len) : 0;
            if (remaining > 0) {
                char pasted[128];
                uint32_t copy_len = clip_size;
                if (copy_len > remaining) copy_len = remaining;
                if (copy_len >= sizeof(pasted)) copy_len = sizeof(pasted) - 1;
                clipboard_paste(pasted, copy_len + 1);
                for (uint32_t i = 0; i < copy_len; i++) {
                    st->input_buffer[st->input_len++] = pasted[i];
                }
                st->input_buffer[st->input_len] = '\0';
                terminal_redraw_current_line(win, st);
            }
        }
        return;
    }
    
    // Handle tab key for completion
    if (c == '\t') {
        // Simple tab completion for commands
        const char* commands[] = {"ls", "cd", "cat", "mkdir", "rm", "help", "cls", "time", "mem", "settings", "log", "savecfg", "exportfs", "run", "install", "fetch", "ping", 0};
        char partial[128];
        util_memset(partial, 0, sizeof(partial));
        
        // Extract the partial command (first word)
        int space_idx = -1;
        for (int i = 0; i < st->input_len; i++) {
            if (st->input_buffer[i] == ' ') {
                space_idx = i;
                break;
            }
        }
        
        if (space_idx == -1) {
            util_strlcpy(partial, st->input_buffer, sizeof(partial));
        } else {
            // Tab completion for files in current directory
            if (st->current_dir) {
                char file_partial[128];
                util_memset(file_partial, 0, sizeof(file_partial));
                for (int i = space_idx + 1; i < st->input_len; i++) {
                    file_partial[i - space_idx - 1] = st->input_buffer[i];
                }
                
                // Find matching file
                for (uint32_t i = 0; i < st->current_dir->child_count; i++) {
                    fs_node_t* child = fs_get_node(st->current_dir->children[i]);
                    if (child && util_strncmp(child->name, file_partial, util_strlen(file_partial)) == 0) {
                        // Complete the filename â€” replace the partial text and
                        // set input_len to the new end (the old code added
                        // name_len to the old len, leaving trailing garbage).
                        int j = 0;
                        while (child->name[j] && space_idx + 1 + j < 127) {
                            st->input_buffer[space_idx + 1 + j] = child->name[j];
                            j++;
                        }
                        st->input_len = space_idx + 1 + j;
                        st->input_buffer[st->input_len] = '\0';
                        terminal_redraw_current_line(win, st);
                        return;
                    }
                }
            }
            return;
        }
        
        // Complete command name
        int match_count = 0;
        const char* match = 0;
        for (int i = 0; commands[i]; i++) {
            if (util_strncmp(commands[i], partial, util_strlen(partial)) == 0) {
                match = commands[i];
                match_count++;
            }
        }
        
        if (match_count == 1 && match) {
            util_strlcpy(st->input_buffer, match, sizeof(st->input_buffer));
            st->input_len = util_strlen(match);
            terminal_redraw_current_line(win, st);
        }
        return;
    }
    
    if (st->escape_state == 1) {
        if (c == '[') st->escape_state = 2;        // CSI: params then final letter
        else if (c == 'O') st->escape_state = 3;   // SS3 (F1-F4): one final char
        else st->escape_state = 0;
        return;
    }
    if (st->escape_state == 3) {
        st->escape_state = 0;   // consume the SS3 final char
        return;
    }
    if (st->escape_state == 2) {
        // CSI parameter bytes (digits, ';') extend the sequence â€” without
        // this, an F-key's "ESC [ 1 5 ~" leaks "5~" into the input line.
        if ((c >= '0' && c <= '9') || c == ';') {
            if (++st->escape_param_len < 8) {
                return;   // stay in state 2, still consuming
            }
            st->escape_param_len = 0;
            st->escape_state = 0;
            return;       // overlong sequence â€” drop it entirely
        }
        st->escape_param_len = 0;
        st->escape_state = 0;
        if (c == 'A' && st->history_count > 0) {
            if (st->history_pos > 0) st->history_pos--;
            terminal_set_input(win, st, st->history[st->history_pos]);
        } else if (c == 'B') {
            if (st->history_pos < st->history_count - 1) {
                st->history_pos++;
                terminal_set_input(win, st, st->history[st->history_pos]);
            } else {
                st->history_pos = st->history_count;
                st->input_len = 0;
                st->input_buffer[0] = '\0';
                terminal_redraw_current_line(win, st);
            }
        }
        return;
    }

    if (c == '\x1B') {
        st->escape_state = 1;
        return;
    }

    if (c == '\b') {
        if (st->input_len > 0) {
            st->input_len--;
            st->input_buffer[st->input_len] = '\0';
            if (st->cursor_col > 2) st->cursor_col--;
            uint32_t x = st->cursor_col * 8 + 5;
            uint32_t y = st->cursor_row * 10 + 5;
            win_fill_rect(win, x, y, 8, 10, COLOR_BLACK);
        }
        return;
    }

    if (c == '\n') {
        st->input_buffer[st->input_len] = '\0'; terminal_print(win, "\n");
        terminal_push_history(st);
        
        // Handle batch file / app execution
        if (util_strncmp(st->input_buffer, "run ", 4) == 0) {
            // Split "run NAME arg1 arg2..." â€” filename up to first space,
            // the rest becomes the app's argv tail.
            char filename[64];
            util_memset(filename, 0, sizeof(filename));
            int fi = 0, i = 4;
            while (st->input_buffer[i] && st->input_buffer[i] != ' ' && fi < 63)
                filename[fi++] = st->input_buffer[i++];
            const char* argline = st->input_buffer + i;
            while (*argline == ' ') argline++;
            if (!*argline) argline = 0;

            fs_node_t* root = fs_get_root();
            if (root) {
                // Search order: terminal cwd, /APPS, root â€” for each of the
                // literal name, name.ELF, and the uppercased variants, so
                // `run selftest` finds /APPS/SELFTEST.ELF like gsh does.
                fs_node_t* apps = fs_find_child(root, "APPS");
                fs_node_t* target = 0;
                char elf_name[64], up_name[64];
                unsigned fl = util_strlen(filename);
                if (fl + 5 < sizeof(elf_name)) {
                    memcpy(elf_name, filename, fl);
                    memcpy(elf_name + fl, ".ELF", 5);
                } else elf_name[0] = 0;
                for (unsigned i = 0; i <= fl && i < sizeof(up_name) - 1; i++) {
                    char c2 = filename[i];
                    up_name[i] = (c2 >= 'a' && c2 <= 'z') ? c2 - 32 : c2;
                }
                const char* cands[4] = { filename, elf_name, up_name, 0 };
                char up_elf[64];
                if (elf_name[0]) {
                    unsigned i = 0;
                    while (elf_name[i] && i < sizeof(up_elf) - 1) {
                        char c2 = elf_name[i];
                        up_elf[i++] = (c2 >= 'a' && c2 <= 'z') ? c2 - 32 : c2;
                    }
                    up_elf[i] = 0;
                    cands[3] = up_elf;
                }
                for (int c = 0; c < 4 && cands[c] && !target; c++) {
                    if (st->current_dir) target = fs_find_child(st->current_dir, cands[c]);
                    if (!target && apps)   target = fs_find_child(apps, cands[c]);
                    if (!target)           target = fs_find_child(root, cands[c]);
                }

                if (target && target->type == FS_FILE && gemini_exe_is_valid(target)) {
                    terminal_print(win, "Launching app: ");
                    terminal_print(win, filename);
                    terminal_print(win, "\n");
                    int pid = gemini_exe_load_args(target, argline);
                    if (pid < 0) {
                        terminal_print(win, "Failed to launch.\n");
                    } else {
                        // Route the app's stdout to a console window so the
                        // output is visible (it otherwise only goes to serial).
                        extern process_t* process_find_by_pid(uint32_t);
                        process_t* proc = process_find_by_pid((uint32_t)pid);
                        if (proc) {
                            window_t* cw = launch_console_window(filename);
                            if (cw) {
                                proc->console_win = cw;
                                console_window_write(cw, "run ", 4);
                                console_window_write(cw, st->input_buffer,
                                                     (uint32_t)util_strlen(st->input_buffer));
                                console_window_write(cw, "\n\n", 2);
                            }
                        }
                    }
                    st->input_len = 0;
                    terminal_print(win, "> ");
                    st->history_pos = st->history_count;
                    return;
                }

                fs_node_t* batch_file = target;
                if (batch_file && batch_file->data && batch_file->type == FS_FILE) {
                    terminal_print(win, "Executing batch file: ");
                    terminal_print(win, filename);
                    terminal_print(win, "\n");
                    
                    // Parse and execute batch file line by line
                    char line_buffer[256];
                    int line_pos = 0;
                    uint32_t line_count = 0;
                    
                    for (uint32_t i = 0; i < batch_file->size && line_count < 100; i++) {
                        char c = batch_file->data[i];
                        if (c == '\n' || c == '\r' || line_pos >= 255) {
                            if (line_pos > 0) {
                                line_buffer[line_pos] = '\0';
                                // Skip empty lines and comments
                                if (line_buffer[0] != '\0' && line_buffer[0] != '#' && line_buffer[0] != ';') {
                                    terminal_print(win, "> ");
                                    terminal_print(win, line_buffer);
                                    terminal_print(win, "\n");
                                    if (!terminal_execute_command(win, st, line_buffer)) {
                                        terminal_print(win, "Unknown command: ");
                                        terminal_print(win, line_buffer);
                                        terminal_print(win, "\n");
                                    }
                                    line_count++;
                                }
                                line_pos = 0;
                            }
                        } else if (c != '\r') {
                            line_buffer[line_pos++] = c;
                        }
                    }
                    
                    terminal_print(win, "\nBatch execution complete.\n");
                } else {
                    terminal_print(win, "File not found: ");
                    terminal_print(win, filename);
                    terminal_print(win, "\n");
                }
            }
        } else {
            // Execute single command using the refactored function
            if (!terminal_execute_command(win, st, st->input_buffer)) {
                terminal_print(win, "Unknown command: ");
                terminal_print(win, st->input_buffer);
                terminal_print(win, "\n");
            }
        }
        
        st->input_len = 0; terminal_print(win, "> ");
        st->history_pos = st->history_count;
    } else if (st->input_len < 127) { 
        st->input_buffer[st->input_len++] = c; 
        char tmp[2] = {c, '\0'}; 
        // Direct call instead of syscall
        win_draw_string(win, st->cursor_col*8+5, st->cursor_row*10+5, tmp, COLOR_GREEN);
        st->cursor_col++; if (st->cursor_col >= TERM_MAX_COLS) { st->cursor_row++; st->cursor_col = 0; }
    }
}

// Repaint a terminal window after resize: retained grid, then the input line.
static void terminal_repaint(window_t* win) {
    if (!win || !win->data) return;
    con_repaint_grid(win);
    terminal_redraw_current_line(win, (terminal_state_t*)win->data);
}

void launch_terminal() {
    // The terminal is a real shell: BASH.ELF interactive, attached to a
    // console window. Input flows keys -> posix stdin ring (ownership is
    // claimed by bash's first console read); output mirrors fd 1/2 writes
    // into the console window. Kernel input echo honors the termios echo
    // flag so readline owns the echo in raw mode.
    extern int gemini_exe_load_args(fs_node_t*, const char*);
    extern int gemini_exe_is_valid(fs_node_t*);
    extern process_t* process_find_by_pid(uint32_t);
    fs_node_t* apps = fs_find_child(fs_get_root(), "APPS");
    fs_node_t* bb = apps ? fs_find_child(apps, "BASH.ELF") : 0;
    if (bb && gemini_exe_is_valid(bb)) {
        int r = gemini_exe_load_args(bb, "-i");
        if (r >= 0) {
            process_t* proc = process_find_by_pid((uint32_t)r);
            if (proc) {
                window_t* cw = launch_console_window("TERMINAL");
                if (cw) {
                    proc->console_win = cw;
                    // Readline may wait for readiness before its first read.
                    // Route keyboard input to the shell as soon as it opens.
                    extern void process_set_stdin_owner(uint32_t);
                    process_set_stdin_owner(proc->pid);
                    return;
                }
            }
        }
    }
    // Fallback: the kernel command processor (no BASH.ELF or spawn failure).
    window_t* win = create_window(100, 100, 500, 350, "TERMINAL");
    if (win) {
        win->type = WINDOW_TYPE_TERMINAL;
        win_fill_rect(win, 0, 0, 498, 328, COLOR_BLACK);
        terminal_state_t* st = (terminal_state_t*)gui_alloc_window_data(win, sizeof(terminal_state_t));
        if (st) {
            memset(st, 0, sizeof(terminal_state_t));
            st->current_dir = fs_get_root();
            st->use_grid = 1;
            st->con_color = COLOR_WHITE;
            win->data = st;
            win->on_resize = terminal_repaint;
        }
        terminal_print(win, "GEMINI TERMINAL\n> ");
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

void launch_log_viewer() {
    window_t* win = create_window(120, 120, 620, 420, "KERNEL LOG");
    if (win) {
        win->type = WINDOW_TYPE_LOG_VIEWER;
        log_viewer_state_t* lv = (log_viewer_state_t*)gui_alloc_window_data(win, sizeof(log_viewer_state_t));
        if (lv) {
            util_memset(lv, 0, sizeof(log_viewer_state_t));
            win->data = lv;
        }
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

void launch_calculator() {
    window_t* win = create_window(200, 200, 280, 350, "CALCULATOR");
    if (win) {
        win->type = WINDOW_TYPE_CALCULATOR;
        calculator_state_t* calc = (calculator_state_t*)gui_alloc_window_data(win, sizeof(calculator_state_t));
        if (calc) {
            util_memset(calc, 0, sizeof(calculator_state_t));
            calc->display[0] = '0';
            calc->display_len = 1;
            calc->value = 0;
            calc->operand = 0;
            calc->operation = 0;
            calc->new_input = 1;
            win->data = calc;
        }
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

void launch_notepad() {
    window_t* win = create_window(150, 150, 500, 400, "NOTEPAD");
    if (win) {
        win->type = WINDOW_TYPE_NOTEPAD;
        notepad_state_t* np = (notepad_state_t*)gui_alloc_window_data(win, sizeof(notepad_state_t));
        if (np) {
            util_memset(np, 0, sizeof(notepad_state_t));
            
            // Initialize autosave fields
            np->autosave_enabled = 1;
            np->last_save_ticks = timer_ticks;
            np->autosave_interval = 500; // Autosave every 500 ticks (~5 seconds)
            util_strlcpy(np->autosave_filename, "notepad.autosave", sizeof(np->autosave_filename));
            
            win->data = np;
            // Draw initial notepad UI
            win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, 0xFFFFFF);
            win_draw_string(win, 20, 30, "Simple Notepad", COLOR_BLACK);
        }
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

void launch_sound_test() {
    window_t* win = create_window(200, 200, 400, 300, "SOUND TEST");
    if (win) {
        win->type = WINDOW_TYPE_SOUND_TEST;
        sound_test_state_t* st = (sound_test_state_t*)gui_alloc_window_data(win, sizeof(sound_test_state_t));
        if (st) {
            util_memset(st, 0, sizeof(sound_test_state_t));
            st->selected_tone = 0;
            win->data = st;
        }
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

void launch_snake() {
    window_t* win = create_window(150, 100, 500, 400, "SNAKE");
    if (win) {
        win->type = WINDOW_TYPE_SNAKE;
        snake_state_t* snake = (snake_state_t*)gui_alloc_window_data(win, sizeof(snake_state_t));
        if (snake) {
            util_memset(snake, 0, sizeof(snake_state_t));
            snake->snake_length = 3;
            snake->snake_x[0] = 10; snake->snake_y[0] = 10;
            snake->snake_x[1] = 9; snake->snake_y[1] = 10;
            snake->snake_x[2] = 8; snake->snake_y[2] = 10;
            snake->direction = 1; // right
            snake->food_x = 15; snake->food_y = 10;
            snake->game_over = 0;
            snake->score = 0;
            snake->running = 1;
            win->data = snake;
        }
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

void launch_pong() {
    window_t* win = create_window(150, 100, 500, 400, "PONG");
    if (win) {
        win->type = WINDOW_TYPE_PONG;
        pong_state_t* pong = (pong_state_t*)gui_alloc_window_data(win, sizeof(pong_state_t));
        if (pong) {
            util_memset(pong, 0, sizeof(pong_state_t));
            pong->paddle1_y = 15;
            pong->paddle2_y = 15;
            pong->ball_x = 25;
            pong->ball_y = 15;
            pong->ball_dx = 1;
            pong->ball_dy = 1;
            pong->score1 = 0;
            pong->score2 = 0;
            pong->game_over = 0;
            pong->running = 1;
            win->data = pong;
        }
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

void launch_geometry_dash() {
    window_t* win = create_window(150, 100, 500, 400, "GEOMETRY DASH");
    if (win) {
        win->type = WINDOW_TYPE_GEOMETRY_DASH;
        geometry_dash_state_t* gd = (geometry_dash_state_t*)gui_alloc_window_data(win, sizeof(geometry_dash_state_t));
        if (gd) {
            util_memset(gd, 0, sizeof(geometry_dash_state_t));
            gd->player_x = 5;
            gd->player_y = 20;
            gd->player_dy = 0;
            gd->jumping = 0;
            gd->obstacle_count = 0;
            gd->score = 0;
            gd->game_over = 0;
            gd->running = 1;
            win->data = gd;
        }
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

void launch_task_manager() {
    window_t* win = create_window(150, 100, 500, 350, "TASK MANAGER");
    if (win) {
        win->type = WINDOW_TYPE_TASK_MANAGER;
        task_manager_state_t* tm = (task_manager_state_t*)gui_alloc_window_data(win, sizeof(task_manager_state_t));
        if (tm) {
            util_memset(tm, 0, sizeof(task_manager_state_t));
            tm->selected_row = 0;
            win->data = tm;
        }
        extern volatile uint8_t gui_redraw_requested; gui_redraw_requested = 1;
    }
}

static int handle_installer_click(window_t* win, uint32_t rel_x, uint32_t rel_y) {
    if (!win || !win->data) return 0;
    installer_state_t* st = (installer_state_t*)win->data;

    if (rel_y >= 40 && rel_y < 74) {
        if (rel_x >= 20 && rel_x < 150) {
            st->target_drive = 0;
            st->completed = 0;
            st->error = 0;
            st->copying = 0;
            st->copied_sectors = 0;
            st->current_lba = 0;
            return 1;
        }
        if (rel_x >= 170 && rel_x < 300) {
            st->target_drive = 1;
            st->completed = 0;
            st->error = 0;
            st->copying = 0;
            st->copied_sectors = 0;
            st->current_lba = 0;
            return 1;
        }
    }

    if (rel_x >= 20 && rel_x < 220 && rel_y >= 130 && rel_y < 170) {
        st->completed = 0;
        st->error = 0;
        st->copied_sectors = 0;
        st->current_lba = 0;

        if (st->target_drive == 0) {
            st->error = 1;
            st->error_code = 3;
            st->error_lba = 0;
            st->copying = 0;
        } else {
            st->copying = 1;
            st->error_code = 0;
        }
        return 1;
    }

    if (rel_x >= 230 && rel_x < 410 && rel_y >= 130 && rel_y < 170) {
        st->copying = 0;
        st->completed = 0;
        st->error = 0;
        st->copied_sectors = 0;
        st->current_lba = 0;
        return 1;
    }

    return 0;
}

const char* get_system_time() {
    static char time_str[16];
    uint8_t h = rtc_get_hour();
    uint8_t m = rtc_get_minute();

    int tz = 0;
    int time24 = 1;
    user_profile_t* profile = user_profile_get_current();
    if (profile) {
        tz = profile->timezone_offset_minutes;
        time24 = profile->time_format_24h;
    } else {
        tz = system_settings.timezone_offset_minutes;
        time24 = system_settings.time_format_24h;
    }

    int total_minutes = (int)h * 60 + (int)m + tz;
    int day_minutes = 24 * 60;
    total_minutes %= day_minutes;
    if (total_minutes < 0) total_minutes += day_minutes;

    int adj_h = total_minutes / 60;
    int adj_m = total_minutes % 60;

    if (time24) {
        time_str[0] = '0' + (adj_h / 10);
        time_str[1] = '0' + (adj_h % 10);
        time_str[2] = ':';
        time_str[3] = '0' + (adj_m / 10);
        time_str[4] = '0' + (adj_m % 10);
        time_str[5] = '\0';
    } else {
        int am = (adj_h < 12);
        int disp_h = adj_h % 12;
        if (disp_h == 0) disp_h = 12;
        int pos = 0;
        if (disp_h >= 10) {
            time_str[pos++] = '0' + (disp_h / 10);
            time_str[pos++] = '0' + (disp_h % 10);
        } else {
            time_str[pos++] = '0' + disp_h;
        }
        time_str[pos++] = ':';
        time_str[pos++] = '0' + (adj_m / 10);
        time_str[pos++] = '0' + (adj_m % 10);
        time_str[pos++] = ' ';
        time_str[pos++] = am ? 'A' : 'P';
        time_str[pos++] = 'M';
        time_str[pos] = '\0';
    }

    return time_str;
}

const char* get_system_date() {
    static char date_str[11]; // YYYY-MM-DD\0
    uint8_t day = 0, month = 0, year = 0;
    rtc_get_date(&day, &month, &year);
    // Year returned as last two digits; assume 2000+
    int full_year = 2000 + (int)year;
    // Format YYYY-MM-DD
    date_str[0] = '0' + ((full_year / 1000) % 10);
    date_str[1] = '0' + ((full_year / 100) % 10);
    date_str[2] = '0' + ((full_year / 10) % 10);
    date_str[3] = '0' + (full_year % 10);
    date_str[4] = '-';
    date_str[5] = '0' + (month / 10);
    date_str[6] = '0' + (month % 10);
    date_str[7] = '-';
    date_str[8] = '0' + (day / 10);
    date_str[9] = '0' + (day % 10);
    date_str[10] = '\0';
    return date_str;
}

void redraw_taskbar_only() {
    gui_request_taskbar_redraw();
}
