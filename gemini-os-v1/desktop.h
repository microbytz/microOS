#ifndef DESKTOP_H
#define DESKTOP_H

#include <stdint.h>
#include "fs.h"

#define DESKTOP_ICON_SIZE 80
#define DESKTOP_GRID_SIZE 112
#define DESKTOP_GRID_PADDING 24
#define TASKBAR_TAB_ICON_SIZE 26
#define TASKBAR_TAB_PAD 7
#define TASKBAR_TAB_WIDTH (TASKBAR_TAB_PAD * 2 + TASKBAR_TAB_ICON_SIZE)

// Desktop environment components
typedef struct {
    char name[32];
    uint32_t x, y;          // Current position (snapped)
    uint32_t grid_x, grid_y; // Grid coordinates
    uint32_t icon_type;
    uint8_t selected;
} desktop_icon_t;

typedef struct {
    uint32_t start_button_x, start_button_y;
    uint32_t start_button_width, start_button_height;
    uint8_t start_menu_open;
    uint32_t start_menu_scroll;
    uint32_t clock_x, clock_y;
    uint32_t height;
    uint8_t volume_popup_open;
} taskbar_t;

// Desktop functions
void init_desktop();
void redraw_desktop();
void process_pending_redraw();
void redraw_taskbar_only();
void draw_desktop_icon(int index);
void clear_start_menu();
void draw_desktop_icons();
void desktop_effects_tick(uint32_t now, uint32_t x, uint32_t y);
void draw_taskbar();
void update_games();
void desktop_network_tick(void);
void draw_start_menu();
int handle_mouse_click(uint32_t x, uint32_t y, uint8_t button);
int handle_mouse_drag(uint32_t x, uint32_t y);
int handle_mouse_release(uint32_t x, uint32_t y, uint8_t btn);
void cycle_windows();

// Application launcher
void launch_file_explorer(fs_node_t* start_dir);
void launch_text_editor(fs_node_t* file);
void launch_terminal();
void launch_installer();
void launch_settings();
void launch_log_viewer();
void launch_browser();

// Autosave for editor apps
void process_autosave();

// System information
const char* get_system_time();
const char* get_system_date();
uint32_t get_available_memory();

#endif
