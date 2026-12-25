typedef struct {
    char query[32];
    unsigned offset;
    unsigned revision;
    unsigned category;
    int installed;
    int search_focus;
    int remove_armed;
    int pending_action;
    char pending_file[48];
} store_view_t;

enum { STORE_REFRESH = 1, STORE_INSTALL, STORE_OPEN, STORE_REMOVE, STORE_UPDATE };
enum { STORE_LIST_TOP = 86, STORE_ROW_HEIGHT = 44 };

static int store_matches(const char *text, const char *query) {
    if (!*query) return 1;
    for (; *text; ++text) {
        unsigned i = 0;
        while (text[i] && query[i] && ascii_upper(text[i]) == ascii_upper(query[i])) ++i;
        if (!query[i]) return 1;
    }
    return 0;
}

static int store_row(const store_view_t *view, unsigned index, store_entry_t *entry) {
    if (view->installed) {
        fs_node_t *files[FS_MAX_CHILDREN];
        fs_node_t *directory = store_directory();
        if (!directory) return 0;
        int count = fs_list_dir(directory, files, FS_MAX_CHILDREN);
        for (int i = 0; i < count; ++i) {
            const char *name = files[i]->name;
            if (files[i]->type != FS_FILE || !store_supported_file(name)) continue;
            char display[32];
            store_display_name(files[i], display, sizeof(display));
            if (!store_matches(display, view->query) && !store_matches(name, view->query)) continue;
            if (index-- != 0) continue;
            util_strlcpy(entry->name, display, sizeof(entry->name));
            util_strlcpy(entry->file, name, sizeof(entry->file));
            util_strlcpy(entry->description, "Installed from the App Store", sizeof(entry->description));
            return 1;
        }
        return 0;
    }
    for (unsigned i = 0; i < store_catalog_count; ++i) {
        const store_entry_t *candidate = &store_catalog[i];
        if (view->category && view->category != candidate->category) continue;
        if (!store_matches(candidate->name, view->query) &&
            !store_matches(candidate->description, view->query)) continue;
        if (index-- == 0) { *entry = *candidate; return 1; }
    }
    return 0;
}

static void store_text(window_t *window, unsigned x, unsigned y, unsigned width,
                       const char *text, uint32_t color) {
    char line[100];
    unsigned length = width / 8;
    if (length >= sizeof(line)) length = sizeof(line) - 1;
    util_strlcpy(line, text, length + 1);
    win_draw_string(window, x, y, line, color);
}

static void store_button(window_t *window, unsigned x, unsigned y, unsigned width,
                         const char *label, int active) {
    uint32_t color = active ? desktop_accent() : 0xDDE5EE;
    win_fill_rect(window, x, y, width, 24, color);
    store_text(window, x + 6, y + 8, width - 10, label,
               active && !desktop_preferences.high_contrast ? COLOR_WHITE : COLOR_BLACK);
}

static unsigned store_rows(window_t *window) {
    unsigned height = window->allocated_height;
    return height > STORE_LIST_TOP + 34 ? (height - STORE_LIST_TOP - 34) / STORE_ROW_HEIGHT : 0;
}

void store_draw(window_t *window) {
    store_view_t *view = window->data;
    unsigned width = window->allocated_width, height = window->allocated_height;
    win_fill_rect(window, 0, 0, width, height, 0xF2F5FA);
    if (!view || width < 380 || height < 165) return;
    store_button(window, 12, 10, 76, "Browse", !view->installed);
    store_button(window, 94, 10, 94, "Installed", view->installed);
    if (!view->installed)
        store_button(window, 194, 10, 88, store_categories[view->category], view->category != 0);
    store_button(window, width - 92, 10, 80, "Refresh", 0);
    win_fill_rect(window, 12, 42, width - 24, 22, COLOR_WHITE);
    win_draw_rect(window, 12, 42, width - 24, 22, view->search_focus ? desktop_accent() : 0xA6B5C8);
    store_text(window, 19, 49, width - 40, *view->query ? view->query : "Search apps", 0x22354B);
    store_text(window, 14, 71, width - 28, view->installed ? "/STOREAPPS" : app_get_repo(), 0x394C63);
    store_entry_t entry;
    unsigned rows = store_rows(window);
    if (!store_row(view, view->offset, &entry))
        store_text(window, 20, STORE_LIST_TOP + 16, width - 40,
                   *view->query ? "No matching apps." :
                   view->installed ? "No apps installed from the Store." : "No apps to display.", 0x394C63);
    for (unsigned i = 0; i < rows && store_row(view, view->offset + i, &entry); ++i) {
        unsigned y = STORE_LIST_TOP + i * STORE_ROW_HEIGHT;
        win_fill_rect(window, 12, y, width - 24, 40, COLOR_WHITE);
        win_fill_rect(window, 19, y + 8, 24, 24, desktop_accent());
        char initial[] = { (char)ascii_upper(entry.name[0]), 0 };
        store_text(window, 27, y + 16, 8, initial,
                   desktop_preferences.high_contrast ? COLOR_BLACK : COLOR_WHITE);
        store_text(window, 53, y + 7, width - 232, entry.name, 0x172839);
        store_text(window, 53, y + 23, width - 232, entry.description, 0x394C63);
        int present = store_find_installed(entry.file) != 0;
        if (view->installed) {
            int armed = view->remove_armed && !util_strcmp(view->pending_file, entry.file);
            store_button(window, width - 172, y + 8, 64, "Open", 1);
            store_button(window, width - 102, y + 8, 90, armed ? "Confirm" : "Remove", 0);
        } else {
            store_button(window, width - 102, y + 8, 90, present ? "Update" : "Install", 1);
        }
    }
    if (view->offset) store_button(window, width - 140, height - 29, 58, "Prev", 0);
    if (rows && store_row(view, view->offset + rows, &entry))
        store_button(window, width - 76, height - 29, 64, "Next", 0);
    store_text(window, 13, height - 21, width - 160, store_status, 0x22354B);
}

static int store_click(window_t *window, unsigned x, unsigned y) {
    store_view_t *view = window->data;
    unsigned width = window->allocated_width, height = window->allocated_height;
    if (!view || width < 380 || height < 165 || view->pending_action) return 1;
    if (y >= 10 && y < 34) {
        if (x >= width - 92) view->pending_action = STORE_REFRESH;
        else if (x >= 12 && x < 188) {
            view->installed = x >= 94;
            view->offset = 0;
        } else if (!view->installed && x >= 194 && x < 282) {
            view->category = (view->category + 1) % 5;
            view->offset = 0;
        }
        view->remove_armed = 0;
    } else if (y >= 42 && y < 64) {
        view->search_focus = 1;
        view->remove_armed = 0;
    } else if (y >= height - 29) {
        unsigned rows = store_rows(window);
        store_entry_t entry;
        if (x >= width - 76 && rows && store_row(view, view->offset + rows, &entry))
            view->offset += rows;
        else if (x >= width - 140 && x < width - 76 && rows)
            view->offset = view->offset > rows ? view->offset - rows : 0;
        view->remove_armed = 0;
    } else if (y >= STORE_LIST_TOP) {
        unsigned row = (y - STORE_LIST_TOP) / STORE_ROW_HEIGHT;
        store_entry_t entry;
        if (row < store_rows(window) && store_row(view, view->offset + row, &entry)) {
            if (x >= width - 102 && view->installed) {
                if (view->remove_armed && !util_strcmp(view->pending_file, entry.file))
                    view->pending_action = STORE_REMOVE;
                view->remove_armed = !view->pending_action;
            } else if (x >= width - (view->installed ? 172 : 102)) {
                view->pending_action = store_find_installed(entry.file) ? (view->installed ? STORE_OPEN : STORE_UPDATE) : STORE_INSTALL;
                view->remove_armed = 0;
            } else view->remove_armed = 0;
            util_strlcpy(view->pending_file, entry.file, sizeof(view->pending_file));
        }
    }
    gui_request_window_redraw(window);
    return 1;
}

void store_key(window_t *window, char key) {
    store_view_t *view = window->data;
    if (!view || view->pending_action) return;
    if (key == '\t') {
        view->installed = !view->installed;
        view->offset = 0;
        view->remove_armed = 0;
        gui_request_window_redraw(window);
        return;
    }
    if (key == 21 && !view->installed) {
        store_entry_t entry;
        if (store_row(view, view->offset, &entry) && store_find_installed(entry.file)) {
            util_strlcpy(view->pending_file, entry.file, sizeof(view->pending_file));
            view->pending_action = STORE_UPDATE;
            gui_request_window_redraw(window);
        }
        return;
    }
    if (key == '\n' || (key == 4 && view->installed)) {
        store_entry_t entry;
        if (store_row(view, view->offset, &entry)) {
            if (key == 4) {
                if (view->remove_armed && !util_strcmp(view->pending_file, entry.file))
                    view->pending_action = STORE_REMOVE;
                view->remove_armed = !view->pending_action;
            } else {
                view->pending_action = store_find_installed(entry.file) ? STORE_OPEN : STORE_INSTALL;
                view->remove_armed = 0;
            }
            util_strlcpy(view->pending_file, entry.file, sizeof(view->pending_file));
            gui_request_window_redraw(window);
        }
        return;
    }
    if (!view->search_focus) return;
    unsigned length = util_strlen(view->query);
    if (key == '\b' && length) view->query[length - 1] = 0;
    else if (key >= 32 && key <= 126 && length + 1 < sizeof(view->query)) {
        view->query[length] = key;
        view->query[length + 1] = 0;
    } else return;
    view->offset = 0;
    view->remove_armed = 0;
    gui_request_window_redraw(window);
}

static void launch_app_store(void) {
    for (int i = 0; i < window_count; ++i) {
        window_t *window = windows[i];
        if (window->type != WINDOW_TYPE_APP_STORE) continue;
        window->visible = 1;
        window->minimized = 0;
        bring_to_front(window);
        gui_request_window_redraw(window);
        return;
    }
    window_t *window = create_window(100, 100, 620, 435, "APP STORE");
    if (!window) return;
    store_view_t *view = gui_alloc_window_data(window, sizeof(*view));
    if (!view) { destroy_window(window); return; }
    window->type = WINDOW_TYPE_APP_STORE;
    view->search_focus = 1;
    view->pending_action = STORE_REFRESH;
    gui_request_window_redraw(window);
}

void store_tick(void) {
    for (int i = 0; i < window_count; ++i) {
        window_t *window = windows[i];
        if (window->type != WINDOW_TYPE_APP_STORE || !window->data) continue;
        store_view_t *view = window->data;
        int action = view->pending_action;
        if (action == STORE_OPEN) {
            fs_node_t *file = store_find_installed(view->pending_file);
            view->pending_action = 0;
            if (file) launch_associated_app(file);
            return;
        }
        if (action == STORE_REFRESH) {
            view->offset = 0;
            store_refresh();
        } else if (action == STORE_INSTALL) {
            store_entry_t entry = {0};
            util_strlcpy(entry.file, view->pending_file, sizeof(entry.file));
            store_install(&entry);
        } else if (action == STORE_UPDATE) {
            store_entry_t entry = {0};
            util_strlcpy(entry.file, view->pending_file, sizeof(entry.file));
            store_update(&entry);
        } else if (action == STORE_REMOVE) {
            store_remove(store_find_installed(view->pending_file));
            view->offset = 0;
        }
        view->pending_action = 0;
        if (action || view->revision != store_revision) {
            view->revision = store_revision;
            gui_request_window_redraw(window);
        }
    }
}
