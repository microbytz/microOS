/* Desktop overlays. All drawing is clipped by the compositor. */
static void update_explorer_view(window_t *win);
static void commit_snap(window_t *win);
int handle_mouse_click(uint32_t x, uint32_t y, uint8_t button);
static void damage_start_menu(void);
#define POLISH_MAGIC 0x44534B31u
#define NOTICE_COUNT 6
typedef struct { char title[32], body[64]; } desktop_notice_t;
static desktop_notice_t notices[NOTICE_COUNT];
static int notice_count, notice_center, toast_visible;
static uint32_t toast_started;
static int snap_kind, preview_index = -1, hover_tab_index = -1;
static uint32_t hover_tab_started;
static char start_query[24];
static int start_keyboard_selected;
static const char *start_items[] = {
    "FILE EXPLORER","TEXT EDITOR","TERMINAL","CALCULATOR","NOTEPAD",
    "SOUND TEST","SNAKE","PONG","GEOMETRY DASH","INSTALLER","SETTINGS",
    "TASK MANAGER","BROWSER","SHUT DOWN","RESTART","OPEN FILE","SAVE FILE","APP STORE","GEMINI STUDIO"
};
static int ascii_upper(int c) { return c >= 'a' && c <= 'z' ? c-32 : c; }
static int start_matches(const char *name) {
    if (!start_query[0]) return 1;
    for (; *name; name++) {
        int j=0;
        while (start_query[j] && name[j] && ascii_upper(name[j])==ascii_upper(start_query[j])) j++;
        if (!start_query[j]) return 1;
    }
    return 0;
}
#define START_STORE_BASE ((int)(sizeof(start_items)/sizeof(start_items[0])))
static fs_node_t *start_store_file(int item) {
    fs_node_t *files[FS_MAX_CHILDREN];
    fs_node_t *dir = store_directory();
    if (!dir || item < START_STORE_BASE) return 0;
    int count = fs_list_dir(dir, files, FS_MAX_CHILDREN);
    int index = item - START_STORE_BASE;
    if (index >= count || files[index]->type != FS_FILE || !store_supported_file(files[index]->name)) return 0;
    return files[index];
}
static const char *start_item_label(int item, char *buffer, unsigned capacity) {
    if (item >= 0 && item < START_STORE_BASE) return start_items[item];
    store_display_name(start_store_file(item), buffer, capacity);
    return buffer;
}
static int start_item_at(int row) {
    if (row < 0) return -1;
    for (int i=0;i<START_STORE_BASE;i++) if (start_matches(start_items[i]) && row--==0) return i;
    fs_node_t *files[FS_MAX_CHILDREN];
    fs_node_t *dir = store_directory();
    if (!dir) return -1;
    int count = fs_list_dir(dir, files, FS_MAX_CHILDREN);
    for (int i=0;i<count;i++) {
        if (files[i]->type != FS_FILE || !store_supported_file(files[i]->name)) continue;
        char name[32];
        store_display_name(files[i], name, sizeof(name));
        if (start_matches(name) && row--==0) return START_STORE_BASE+i;
    }
    return -1;
}
void desktop_toggle_start(void) {
    taskbar.start_menu_open = !taskbar.start_menu_open;
    taskbar.start_menu_scroll=0; start_query[0]=0; menu_fading=0; start_keyboard_selected=0;
    damage_start_menu(); gui_request_taskbar_redraw();
}
int desktop_start_move(int delta) {
    if (!taskbar.start_menu_open) return 0;
    int next=(int)taskbar.start_menu_scroll+delta;
    if (next>=0 && start_item_at(next)>=0) taskbar.start_menu_scroll=next;
    start_keyboard_selected=1;
    damage_start_menu(); return 1;
}
int desktop_global_key(char key) {
    if (!taskbar.start_menu_open) return 0;
    if (key==27) { desktop_toggle_start(); return 1; }
    if (key==9) return desktop_start_move(1);
    if (key=='\n' || key=='\r') {
        if (start_item_at(taskbar.start_menu_scroll)>=0)
            handle_mouse_click(TASKBAR_SIDE_MARGIN+45,
                get_screen_height()-taskbar.height-START_MENU_HEIGHT-8+40,MOUSE_LEFT);
        return 1;
    }
    int n=0; while (start_query[n]) n++;
    if (key=='\b') { if (n) start_query[n-1]=0; }
    else if (key>=32 && key<=126 && n<(int)sizeof(start_query)-1) {
        start_query[n]=key; start_query[n+1]=0;
    }
    taskbar.start_menu_scroll=0; start_keyboard_selected=0; damage_start_menu();
    return 1;
}
void desktop_snap_focused(int kind) {
    window_t *win=get_focused_window();
    if (!win) return;
    snap_kind=kind; commit_snap(win); snap_kind=0;
}

static effect_rect_t notice_rect(void) {
    uint32_t sw = get_screen_width(), sh = get_screen_height();
    uint32_t w = sw < 330 ? sw : 330, h = notice_center ? 250 : 72;
    if (h + taskbar.height + 8 > sh) h = sh > taskbar.height + 8 ? sh - taskbar.height - 8 : 0;
    return (effect_rect_t){sw - w, sh - taskbar.height - 8 - h, w, h};
}
static void damage_polish_rect(effect_rect_t r) { if (r.w && r.h) gui_request_damage(r.x,r.y,r.w,r.h); }
void desktop_notify(const char *title, const char *message) {
    for (int i = NOTICE_COUNT - 1; i > 0; --i) notices[i] = notices[i-1];
    util_strlcpy(notices[0].title, title ? title : "Desktop", sizeof(notices[0].title));
    util_strlcpy(notices[0].body, message ? message : "", sizeof(notices[0].body));
    if (notice_count < NOTICE_COUNT) notice_count++;
    toast_started = frame_clock_ticks;
    toast_visible = !notice_center;
    damage_polish_rect(notice_rect());
}
static int tab_at(uint32_t x, uint32_t y, uint32_t *left) {
    uint32_t tx = taskbar.start_button_x + taskbar.start_button_width + 38;
    uint32_t ty = taskbar.start_button_y + 4;
    uint32_t limit = get_screen_width() > 154 ? get_screen_width() - 154 : 0;
    if (y < ty || y >= ty + taskbar.start_button_height - 8) return -1;
    for (int i = 0; i < window_count; ++i) {
        if (!windows[i]->visible && !windows[i]->minimized) continue;
        if (tx + TASKBAR_TAB_WIDTH > limit) break;
        if (x >= tx && x < tx + TASKBAR_TAB_WIDTH) { if (left) *left = tx; return i; }
        tx += TASKBAR_TAB_WIDTH + 8;
    }
    return -1;
}
static effect_rect_t preview_rect(void) {
    uint32_t sw = get_screen_width(), sh = get_screen_height(), w = sw < 190 ? sw : 190;
    uint32_t x = taskbar.start_button_x + taskbar.start_button_width + 38;
    for (int i = 0; i < preview_index && i < window_count; i++)
        if (windows[i]->visible || windows[i]->minimized) x += TASKBAR_TAB_WIDTH + 8;
    if (x > sw - w) x = sw - w;
    uint32_t h = sh > taskbar.height + 132 ? 124 : 0;
    return (effect_rect_t){x, h ? sh - taskbar.height - h - 4 : 0, w, h};
}
static effect_rect_t snap_rect(int kind) {
    uint32_t w = get_screen_width(), h = get_screen_height() - taskbar.height;
    if (kind == 1) return (effect_rect_t){0,0,w/2,h};
    if (kind == 2) return (effect_rect_t){w/2,0,w-w/2,h};
    if (kind == 3) return (effect_rect_t){0,0,w,h};
    return (effect_rect_t){0,0,0,0};
}
static void set_snap_kind(int kind) {
    if (kind == snap_kind) return;
    damage_polish_rect(snap_rect(snap_kind));
    snap_kind = kind;
    damage_polish_rect(snap_rect(snap_kind));
}
static void commit_snap(window_t *win) {
    if (!win || !snap_kind) return;
    effect_rect_t r = snap_rect(snap_kind);
    damage_window(win);
    win->old_x = win->x; win->old_y = win->y;
    win->old_width = win->width; win->old_height = win->height;
    win->x = r.x; win->y = r.y; win->width = r.w; win->height = r.h;
    win->maximized = snap_kind == 3;
    reallocate_window_buffer(win, r.w, r.h);
    if (win->on_resize) win->on_resize(win);
    else if (win->type == WINDOW_TYPE_EXPLORER) update_explorer_view(win);
    damage_window(win);
}
static void polish_tick(uint32_t now, uint32_t x, uint32_t y) {
    if (toast_visible && now - toast_started >= 400) {
        damage_polish_rect(notice_rect()); toast_visible = 0;
    }
    int index = (dragging_window || taskbar.start_menu_open || notice_center) ? -1 : tab_at(x,y,0);
    if (index != hover_tab_index) {
        if (preview_index >= 0) damage_polish_rect(preview_rect());
        preview_index = -1; hover_tab_index = index; hover_tab_started = now;
    } else if (index >= 0 && preview_index < 0 && now - hover_tab_started >= 45) {
        preview_index = index; damage_polish_rect(preview_rect());
    }
}
static void draw_polish_overlays(void) {
    if (snap_kind) {
        effect_rect_t r = snap_rect(snap_kind);
        gui_blend_black_rect(r.x,r.y,r.w,r.h,55);
        draw_rect(r.x+2,r.y+2,r.w-4,r.h-4,desktop_accent());
    }
    if (preview_index >= 0 && preview_index < window_count) {
        window_t *win = windows[preview_index];
        effect_rect_t r = preview_rect();
        if (r.h && win->framebuffer && win->allocated_width && win->allocated_height) {
            fill_rect(r.x,r.y,r.w,r.h,0x20252E);
            draw_ui_string(r.x+8,r.y+4,win->title,0xFFFFFF,r.w-16);
            uint32_t iw = r.w-16, ih = r.h-26;
            for (uint32_t yy=0; yy<ih; yy++)
                for (uint32_t xx=0; xx<iw; xx++) {
                    uint32_t sx = xx * win->allocated_width / iw;
                    uint32_t sy = yy * win->allocated_height / ih;
                    set_pixel(r.x+8+xx,r.y+20+yy,win->framebuffer[sy*win->stride+sx]);
                }
            draw_rect(r.x,r.y,r.w,r.h,desktop_accent());
        }
    }
    if (notice_center || toast_visible) {
        effect_rect_t r = notice_rect();
        if (r.w < 32 || r.h < 32) return;
        fill_rect(r.x,r.y,r.w,r.h,0x20252E);
        fill_rect(r.x,r.y,4,r.h,desktop_accent());
        draw_ui_string(r.x+12,r.y+6,notice_center ? "NOTIFICATIONS" : notices[0].title,0xFFFFFF,r.w-44);
        draw_ui_string(r.x+r.w-24,r.y+6,"X",0xFFFFFF,16);
        if (notice_center) {
            draw_ui_string(r.x+12,r.y+26,"Clear all",0x9BC7FF,r.w-24);
            for (int i=0; i<notice_count && 48+(uint32_t)i*32+26 <= r.h; i++) {
                draw_ui_string(r.x+12,r.y+48+i*32,notices[i].title,0xFFFFFF,r.w-24);
                draw_ui_string(r.x+12,r.y+61+i*32,notices[i].body,0xCDD6E3,r.w-24);
            }
        } else draw_ui_string(r.x+12,r.y+28,notices[0].body,0xCDD6E3,r.w-24);
    }
}
static int polish_click(uint32_t x, uint32_t y) {
    if (notice_center) {
        effect_rect_t r = notice_rect();
        if (point_in_rect(x,y,r) && y >= r.y+24 && y < r.y+44) { notice_count=0; damage_polish_rect(r); return 1; }
        damage_polish_rect(r); notice_center = 0;
        if (point_in_rect(x,y,r)) return 1;
    }
    if (y >= get_screen_height()-taskbar.height && x >= get_screen_width()-132) {
        toast_visible = 0; notice_center = 1; damage_polish_rect(notice_rect()); return 1;
    }
    if (toast_visible && point_in_rect(x,y,notice_rect())) {
        damage_polish_rect(notice_rect()); toast_visible = 0; notice_center = 1;
        damage_polish_rect(notice_rect()); return 1;
    }
    return 0;
}
void desktop_toggle_notifications(void) {
    if (notice_center) {
        damage_polish_rect(notice_rect());
        notice_center=0;
    } else {
        if (toast_visible) damage_polish_rect(notice_rect());
        toast_visible=0;
        notice_center=1;
        damage_polish_rect(notice_rect());
    }
}
