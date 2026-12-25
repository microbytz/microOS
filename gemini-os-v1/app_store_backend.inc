/* Uses the same HTTP client and single-transfer scheduler as appget. */
store_entry_t store_catalog[STORE_CATALOG_CAPACITY];
unsigned store_catalog_count;
unsigned store_revision;
const char *store_status = "Refresh to load the catalog.";
const char *const store_categories[5] = {"All", "Utilities", "Games", "Demos", "Other"};

static void store_report(const char *message) {
    store_status = message;
    ++store_revision;
    serial_write_string("APP STORE: ");
    serial_write_string(message);
    serial_write_string("\r\n");
}

static int store_name_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '_';
}

static char store_lower(char c) {
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static int store_package_file(const char *name) {
    unsigned dot = 0;
    while (store_name_char(name[dot])) ++dot;
    return dot > 0 && dot <= 11 && name[dot] == '.' &&
           store_lower(name[dot + 1]) == 'g' && store_lower(name[dot + 2]) == 'p' &&
           store_lower(name[dot + 3]) == 'k' && name[dot + 4] == 0;
}

int store_supported_file(const char *name) {
    unsigned dot = 0;
    while (store_name_char(name[dot])) ++dot;
    if (!dot || dot > 42 || name[dot] != '.') return 0;
    const char *extension = name + dot + 1;
    unsigned length = util_strlen(extension);
    if (length == 3)
        return store_lower(extension[0]) == 'e' && store_lower(extension[1]) == 'l' &&
               store_lower(extension[2]) == 'f';
    return length == 4 && store_lower(extension[0]) == 'g' &&
           store_lower(extension[1]) == 'e' && store_lower(extension[2]) == 'x' &&
           store_lower(extension[3]) == 'e';
}

static int store_catalog_token(const uint8_t **cursor, const uint8_t *end,
                               char *out, unsigned capacity, int allow_dot) {
    while (*cursor < end && (**cursor == ' ' || **cursor == '\t')) ++*cursor;
    unsigned length = 0;
    while (*cursor < end && **cursor != ' ' && **cursor != '\t') {
        char c = (char)*(*cursor)++;
        if ((!store_name_char(c) && !(allow_dot && c == '.')) || length + 1 >= capacity)
            return 0;
        out[length++] = c;
    }
    out[length] = 0;
    return length != 0;
}

static void store_read_catalog(const uint8_t *data, uint32_t length) {
    store_catalog_count = 0;
    const uint8_t *end = data + length;
    while (data < end && store_catalog_count < STORE_CATALOG_CAPACITY) {
        const uint8_t *line = data;
        while (data < end && *data != '\n') ++data;
        const uint8_t *line_end = data;
        if (data < end) ++data;
        if (line_end > line && line_end[-1] == '\r') --line_end;
        store_entry_t *entry = &store_catalog[store_catalog_count];
        if (!store_catalog_token(&line, line_end, entry->name, sizeof(entry->name), 0) ||
            !store_catalog_token(&line, line_end, entry->file, sizeof(entry->file), 1) ||
            !store_package_file(entry->file)) continue;
        while (line < line_end && (*line == ' ' || *line == '\t')) ++line;
        entry->category = 4;
        if (line < line_end && *line == '[') {
            for (unsigned category = 1; category < 5; ++category) {
                const char *label = store_categories[category];
                unsigned size = util_strlen(label);
                if (line_end - line < size + 2 || line[size + 1] != ']' ||
                    util_strncmp((const char *)line + 1, label, size)) continue;
                entry->category = category;
                line += size + 2;
                while (line < line_end && *line == ' ') ++line;
                break;
            }
        }
        unsigned count = 0;
        while (line < line_end && count + 1 < sizeof(entry->description)) {
            uint8_t c = *line++;
            entry->description[count++] = c >= 32 && c < 127 ? (char)c : ' ';
        }
        entry->description[count] = 0;
        ++store_catalog_count;
    }
    store_report(store_catalog_count ? "Catalog ready." : "No compatible apps in this catalog.");
}

fs_node_t *store_directory(void) {
    fs_node_t *directory = fs_find_child(fs_get_root(), "STOREAPPS");
    return directory && directory->type == FS_DIRECTORY ? directory : 0;
}

fs_node_t *store_find_installed(const char *name) {
    char canonical[48];
    if (store_package_file(name)) {
        unsigned n = 0;
        while (name[n] != '.') {
            char c = name[n];
            canonical[n++] = c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
        }
        util_strlcpy(canonical + n, ".ELF", sizeof(canonical) - n);
        fs_node_t* file = fs_find_child(store_directory(), canonical);
        if (file && file->type == FS_FILE) return file;
        util_strlcpy(canonical + n, ".GEXE", sizeof(canonical) - n);
        file = fs_find_child(store_directory(), canonical);
        return file && file->type == FS_FILE ? file : 0;
    }
    if (!store_supported_file(name)) return 0;
    unsigned i = 0;
    for (; name[i]; ++i) {
        char c = name[i];
        canonical[i] = c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
    }
    canonical[i] = 0;
    fs_node_t *file = fs_find_child(store_directory(), canonical);
    return file && file->type == FS_FILE ? file : 0;
}

static char store_pending_name[32];

static fs_node_t *store_info_directory(void) {
    fs_node_t *dir = fs_find_child(fs_get_root(), "STOREINFO");
    return dir && dir->type == FS_DIRECTORY ? dir : 0;
}

void store_display_name(const fs_node_t *file, char *out, unsigned capacity) {
    if (!capacity) return;
    out[0] = 0;
    if (!file) return;
    fs_node_t *info = fs_find_child(store_info_directory(), file->name);
    if (info && info->type == FS_FILE && info->data && info->size > 0 && info->size <= 32) {
        unsigned n = 0;
        while (n + 1 < capacity && n < info->size && info->data[n] >= 32 && info->data[n] < 127) {
            out[n] = (char)info->data[n];
            ++n;
        }
        out[n] = 0;
        if (n) return;
    }
    util_strlcpy(out, file->name, capacity);
    for (unsigned i = 0; out[i]; ++i) {
        if (out[i] == '.') { out[i] = 0; break; }
    }
}

static int store_update_requested;

static int store_version_valid(const char *s) {
    unsigned parts = 0;
    while (*s) {
        unsigned digits = 0;
        while (*s >= '0' && *s <= '9') { ++s; if (++digits > 6) return 0; }
        if (!digits || ++parts > 4) return 0;
        if (!*s) return 1;
        if (*s++ != '.' || !*s) return 0;
    }
    return 0;
}
static int store_version_cmp(const char *a, const char *b) {
    for (unsigned i = 0; i < 4; ++i) {
        unsigned x = 0, y = 0;
        while (*a >= '0' && *a <= '9') x = x * 10 + (*a++ - '0');
        while (*b >= '0' && *b <= '9') y = y * 10 + (*b++ - '0');
        if (x != y) return x > y ? 1 : -1;
        if (*a == '.') ++a;
        if (*b == '.') ++b;
    }
    return 0;
}
static int store_manifest_version(const uint8_t *payload, uint32_t size, char out[25]) {
    if (size < 512) return 0;
    uint32_t n = appget_oct(payload + 124, 12);
    if (n > size - 512 || n > 4096) return 0;
    const uint8_t *p = payload + 512, *end = p + n;
    while (p < end) {
        const uint8_t *line = p;
        while (p < end && *p != '\n') ++p;
        const uint8_t *stop = p;
        if (p < end) ++p;
        if (stop > line && stop[-1] == '\r') --stop;
        if (stop - line > 8 && !memcmp(line, "VERSION ", 8)) {
            unsigned len = (unsigned)(stop - line - 8);
            if (len >= 25) return 0;
            memcpy(out, line + 8, len); out[len] = 0;
            return store_version_valid(out);
        }
    }
    return 0;
}
static void store_save_download(const char *name, const uint8_t *data, uint32_t length,
                                const char *version) {
    if (length > FS_FILE_SECTORS * 512u) {
        store_report("Package exceeds the filesystem limit."); return;
    }
    fs_node_t candidate = {0};
    candidate.type = FS_FILE; candidate.data = (uint8_t *)data;
    candidate.size = candidate.allocated_size = length;
    if (!gemini_exe_is_valid(&candidate)) { store_report("Rejected invalid executable."); return; }
    fs_node_t *dir = store_directory();
    if (!dir) dir = fs_create_dir(fs_get_root(), "STOREAPPS");
    if (!dir) { store_report("Store directory unavailable."); return; }
    fs_node_t *old = store_find_installed(name);
    if ((!store_update_requested && old) ||
        (store_update_requested && (!old || util_strcmp(old->name, name)))) {
        store_report("Installation state changed."); return;
    }
    fs_node_t *vd = fs_find_child(fs_get_root(), "STOREVERS");
    if (!vd) vd = fs_create_dir(fs_get_root(), "STOREVERS");
    if (!vd) { store_report("Could not save version information."); return; }
    fs_node_t *vn = fs_find_child(vd, name);
    char previous[25] = {0};
    if (vn) {
        if (!vn->data || vn->size >= sizeof(previous)) { store_report("Invalid installed version."); return; }
        memcpy(previous, vn->data, vn->size);
        if (!store_version_valid(previous)) { store_report("Invalid installed version."); return; }
        if (store_update_requested && store_version_cmp(version, previous) <= 0) {
            store_report("Installed version is current or newer."); return;
        }
    }
    int created_version = !vn;
    if (!vn) vn = fs_create_file(vd, name, 25);
    if (!vn || !vn->data || vn->allocated_size < 25) {
        store_report("Could not save version information."); return;
    }
    fs_node_t *file = 0, *backup = 0, *info = 0;
    if (old) {
        if (fs_find_child(dir, "PENDING.TMP") || fs_find_child(dir, "BACKUP.TMP")) {
            if (created_version) fs_delete_permanent(vn);
            store_report("An earlier update needs recovery."); return;
        }
        file = fs_create_file(dir, "PENDING.TMP", length);
    } else file = fs_create_file(dir, name, length);
    if (!file || !file->data) {
        if (created_version) fs_delete_permanent(vn);
        store_report("Could not allocate space for this app."); return;
    }
    memcpy(file->data, data, length); fs_mark_dirty(file);
    if (old) {
        if (fs_move(old, dir, "BACKUP.TMP") != 0) {
            fs_delete_permanent(file);
            if (created_version) fs_delete_permanent(vn);
            store_report("Could not stage update."); return;
        }
        backup = old;
        if (fs_move(file, dir, name) != 0) {
            fs_move(backup, dir, name); fs_delete_permanent(file);
            if (created_version) fs_delete_permanent(vn);
            store_report("Could not replace app."); return;
        }
    } else if (store_pending_name[0]) {
        fs_node_t *info_dir = store_info_directory();
        if (!info_dir) info_dir = fs_create_dir(fs_get_root(), "STOREINFO");
        unsigned n = util_strlen(store_pending_name);
        if (info_dir) info = fs_create_file(info_dir, name, n);
        if (!info) {
            fs_delete_permanent(file);
            if (created_version) fs_delete_permanent(vn);
            store_report("Could not save app information."); return;
        }
        memcpy(info->data, store_pending_name, n); fs_mark_dirty(info);
    }
    unsigned n = util_strlen(version);
    memcpy(vn->data, version, n); vn->size = n; fs_mark_dirty(vn);
    if (fs_sync() != 0) {
        fs_delete_permanent(file);
        if (backup) fs_move(backup, dir, name);
        if (info) fs_delete_permanent(info);
        if (created_version) fs_delete_permanent(vn);
        else { memcpy(vn->data, previous, util_strlen(previous)); vn->size = util_strlen(previous); fs_mark_dirty(vn); }
        fs_sync(); store_report("Could not save the app to disk."); return;
    }
    if (backup) { fs_delete_permanent(backup); fs_sync(); }
    store_report(old ? "App updated." : "App installed.");
    desktop_notify("App Store", old ? "App updated." : "App installed.");
}

static int store_fetch(const char *file, uint8_t mode) {
    if (appget.active || !network_is_ready()) {
        store_report(appget.active ? "Another download is running." : "Network unavailable.");
        return -1;
    }
    char url[192];
    util_strlcpy(url, appget_repo, sizeof(url));
    util_strlcat(url, "/", sizeof(url));
    util_strlcat(url, file, sizeof(url));
    if (appget_start_fetch(url, mode == MODE_STORE_FILE ? file : 0, 0, mode) != 0) {
        store_report("Could not start download.");
        return -1;
    }
    store_report(mode == MODE_STORE_FILE ? "Downloading app..." : "Loading catalog...");
    return 0;
}

int store_refresh(void) {
    store_catalog_count = 0;
    return store_fetch("INDEX", MODE_STORE_INDEX);
}

int store_install(const store_entry_t *entry) {
    if (!entry || !store_package_file(entry->file)) return -1;
    if (store_find_installed(entry->file)) {
        store_report("This app is already installed.");
        return -1;
    }
    if (appget.active) {
        store_report("Another download is running.");
        return -1;
    }
    store_update_requested = 0;
    store_pending_name[0] = 0;
    for (unsigned i = 0; i < store_catalog_count; ++i) {
        if (!util_strcmp(store_catalog[i].file, entry->file)) {
            util_strlcpy(store_pending_name, store_catalog[i].name, sizeof(store_pending_name));
            break;
        }
    }
    if (entry->name[0]) util_strlcpy(store_pending_name, entry->name, sizeof(store_pending_name));
    return store_fetch(entry->file, MODE_STORE_FILE);
}

int store_update(const store_entry_t *entry) {
    if (!entry || !store_package_file(entry->file) || !store_find_installed(entry->file)) return -1;
    if (appget.active) { store_report("Another download is running."); return -1; }
    store_update_requested = 1;
    int r = store_fetch(entry->file, MODE_STORE_FILE);
    if (r < 0) store_update_requested = 0;
    return r;
}

int store_remove(fs_node_t *file) {
    fs_node_t *directory = store_directory();
    if (!directory || !file || !store_supported_file(file->name) ||
        fs_find_child(directory, file->name) != file) return -1;
    /* Persist the directory entry removal before releasing its data blocks. */
    fs_node_t *version = fs_find_child(fs_find_child(fs_get_root(), "STOREVERS"), file->name);
    fs_node_t *info = fs_find_child(store_info_directory(), file->name);
    if (info && info->type != FS_FILE) info = 0;
    file->in_use = 0;
    if (info) info->in_use = 0;
    if (version) version->in_use = 0;
    int result = fs_sync();
    file->in_use = 1;
    if (info) info->in_use = 1;
    if (version) version->in_use = 1;
    if (result != 0) {
        store_report("Could not save removal. The app is still installed.");
        return -1;
    }
    fs_delete_permanent(file);
    if (info) fs_delete_permanent(info);
    if (version) fs_delete_permanent(version);
    fs_sync();
    store_report("App removed.");
    desktop_notify("App Store", "App removed.");
    return 0;
}
