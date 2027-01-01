#include "fs.h"
#include "util.h"
#include "pmm.h"
#include "ata.h"

// Static pool of filesystem nodes
static fs_node_t nodes[FS_MAX_NODES];
static int node_count = 0;

// Disk layout constants for bitmap allocation
#define DISK_TOTAL_SECTORS 98304 // 48MB image / 512 (raw -drive; ISO capped at 32MB)
// Number of usable sectors for file data
static const uint32_t usable_sectors = (DISK_TOTAL_SECTORS - FS_DATA_LBA_START);
// Bitmap buffer (reserved on-disk at FS_BITMAP_LBA, FS_BITMAP_SECTORS sectors)
static uint8_t disk_bitmap[FS_BITMAP_SECTORS * 512];
static uint8_t disk_bitmap_loaded = 0;

// Helper: string compare (no libc)
static int fs_strcmp(const char* a, const char* b) {
    while (*a && *b) {
        char ca = *a;
        char cb = *b;
        if (ca >= 'a' && ca <= 'z') ca -= 'a' - 'A';
        if (cb >= 'a' && cb <= 'z') cb -= 'a' - 'A';
        if (ca != cb) break;
        a++;
        b++;
    }
    char ca = *a;
    char cb = *b;
    if (ca >= 'a' && ca <= 'z') ca -= 'a' - 'A';
    if (cb >= 'a' && cb <= 'z') cb -= 'a' - 'A';
    return (int)(uint8_t)ca - (int)(uint8_t)cb;
}

// Helper: string copy (no libc). Names are stored uppercase — path
// resolution uppercases lookups, so storage must match that convention.
static void fs_strcpy(char* dst, const char* src, int max) {
    int i;
    for (i = 0; i < max - 1 && src[i]; i++) {
        char c = src[i];
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        dst[i] = c;
    }
    dst[i] = '\0';
}

// Allocate a new node from the pool
static uint16_t fs_next_generation = 0;

static fs_node_t* alloc_node(void) {
    fs_node_t* n = 0;
    // Reuse any free slot first so we don't exhaust the index pool after loading
    for (int i = 0; i < node_count; i++) {
        if (!nodes[i].in_use) { n = &nodes[i]; break; }
    }
    if (!n) {
        if (node_count >= FS_MAX_NODES) return 0;
        n = &nodes[node_count++];
    }
    uint16_t gen = n->generation; // survives memset — generation must not reset
    memset(n, 0, sizeof(fs_node_t));
    n->in_use = 1;
    n->parent = -1;
    n->child_count = 0;
    n->generation = gen + 1;
    if (!n->generation) n->generation = 1;
    return n;
}

// Opaque handle <-> node mapping for ring-3 callers. Stale handles (deleted
// or reused slots) fail the generation check.
uint32_t fs_node_handle(fs_node_t* node) {
    if (!fs_node_valid(node)) return 0;
    uint32_t idx = (uint32_t)(node - &nodes[0]);
    return (idx << 16) | (uint32_t)(node->generation & 0xFFFF);
}

fs_node_t* fs_node_from_handle(uint32_t handle) {
    uint32_t idx = handle >> 16;
    if (idx >= (uint32_t)node_count) return 0;
    fs_node_t* n = &nodes[idx];
    if (!n->in_use) return 0;
    if (n->generation != (uint16_t)(handle & 0xFFFF)) return 0;
    return n;
}

// Shared writable directory for ring-3 apps (created on demand).
fs_node_t* fs_get_appdata(void) {
    fs_node_t* root = fs_get_root();
    if (!root) return 0;
    fs_node_t* d = fs_find_child(root, "APPDATA");
    if (!d) d = fs_create_dir(root, "APPDATA");
    return d;
}

// /dev/null — a zero-size magic node: reads EOF naturally, writes are
// discarded in the syscall layer (recognized by node pointer). Shells
// redirect noise here constantly; without it bash's 2>/dev/null idiom
// fails the whole command at redirection time.
fs_node_t* fs_get_devnull(void) {
    static fs_node_t* cached = 0;
    if (cached) return cached;
    fs_node_t* root = fs_get_root();
    if (!root) return 0;
    fs_node_t* dev = fs_find_child(root, "DEV");
    if (!dev) dev = fs_create_dir(root, "DEV");
    if (!dev) return 0;
    fs_node_t* n = fs_find_child(dev, "NULL");
    if (!n) n = fs_create_file(dev, "NULL", 0);
    if (n) cached = n;
    return n;
}

int fs_node_under(fs_node_t* node, fs_node_t* ancestor) {
    int depth = 0;
    while (node && ancestor && depth++ < 64) {
        if (node == ancestor) return 1;
        if (node->parent < 0) return 0;
        node = fs_get_node(node->parent);
    }
    return 0;
}

// --- Disk bitmap helpers ---
static int disk_bitmap_load(void) {
    // Read bitmap sectors from disk into disk_bitmap
    for (uint32_t s = 0; s < FS_BITMAP_SECTORS; s++) {
        if (ata_read_sector(FS_BITMAP_LBA + s, disk_bitmap + s * 512) != 0) {
            // initialize to zeros if read fails
            memset(disk_bitmap, 0, FS_BITMAP_SECTORS * 512);
            disk_bitmap_loaded = 0;
            return -1;
        }
    }
    disk_bitmap_loaded = 1;
    return 0;
}

static int disk_bitmap_save(void) {
    for (uint32_t s = 0; s < FS_BITMAP_SECTORS; s++) {
        if (ata_write_sector(FS_BITMAP_LBA + s, disk_bitmap + s * 512) != 0) return -1;
    }
    return 0;
}

static inline int disk_test_bit(uint32_t idx) {
    if (idx >= usable_sectors) return 1;
    uint32_t byte = idx >> 3;
    uint8_t bit = idx & 7;
    return (disk_bitmap[byte] >> bit) & 1;
}

static inline void disk_set_bit(uint32_t idx) {
    if (idx >= usable_sectors) return;
    uint32_t byte = idx >> 3;
    uint8_t bit = idx & 7;
    disk_bitmap[byte] |= (1 << bit);
}

static inline void disk_clear_bit(uint32_t idx) {
    if (idx >= usable_sectors) return;
    uint32_t byte = idx >> 3;
    uint8_t bit = idx & 7;
    disk_bitmap[byte] &= ~(1 << bit);
}

// Find a contiguous run of free sectors of length 'count'. Returns start index
// relative to FS_DATA_LBA_START, or 0xFFFFFFFF if none found.
static uint32_t disk_find_free_run(uint32_t count) {
    if (count == 0 || count > usable_sectors) return 0xFFFFFFFF;
    uint32_t limit = usable_sectors - count;
    for (uint32_t i = 0; i <= limit; i++) {
        uint8_t ok = 1;
        for (uint32_t j = 0; j < count; j++) {
            if (disk_test_bit(i + j)) { ok = 0; i += j; break; }
        }
        if (ok) return i;
    }
    return 0xFFFFFFFF;
}

static void disk_mark_run(uint32_t start, uint32_t count, int set) {
    for (uint32_t j = 0; j < count; j++) {
        if (set) disk_set_bit(start + j); else disk_clear_bit(start + j);
    }
}

// Get a node by index
fs_node_t* fs_get_node(int index) {
    if (index < 0 || index >= node_count) return 0;
    return &nodes[index];
}

// Get index of a node
int fs_get_index(fs_node_t* node) {
    if (!node) return -1;
    int idx = (int)(node - nodes);
    if (idx < 0 || idx >= node_count) return -1;
    return idx;
}

// Get root directory
fs_node_t* fs_get_root(void) {
    if (node_count == 0) return 0;
    return &nodes[0];
}

// Create a directory
fs_node_t* fs_create_dir(fs_node_t* parent, const char* name) {
    if (name && util_strlen(name) >= FS_MAX_NAME) return 0; // would truncate
    if (parent && parent->child_count >= FS_MAX_CHILDREN) return 0;
    if (parent && name && fs_find_child(parent, name)) return 0;
    fs_node_t* dir = alloc_node();
    if (!dir) return 0;

    fs_strcpy(dir->name, name, FS_MAX_NAME);
    dir->type = FS_DIRECTORY;
    dir->size = 0;

    if (parent) {
        dir->parent = fs_get_index(parent);
        parent->children[parent->child_count++] = fs_get_index(dir);
    }

    return dir;
}

// Create a file
fs_node_t* fs_create_file(fs_node_t* parent, const char* name, uint32_t size) {
    if (name && util_strlen(name) >= FS_MAX_NAME) return 0; // would truncate
    if (parent && !fs_check_permission(parent, FS_PERM_WRITE)) return 0;
    if (parent && parent->child_count >= FS_MAX_CHILDREN) return 0;
    // No duplicate names in a directory — a shadow file would shadow lookups.
    if (parent && name && fs_find_child(parent, name)) return 0;
    if (size > 16 * 1024 * 1024) return 0;   // pages_needed arithmetic would wrap
    fs_node_t* file = alloc_node();
    if (!file) {
        serial_write_string("FS: alloc_node failed (max nodes)\r\n");
        return 0;
    }

    fs_strcpy(file->name, name, FS_MAX_NAME);
    file->type = FS_FILE;
    file->size = size;

    // Mark as not yet allocated on disk; allocation will happen on fs_sync
    file->lba_start = 0xFFFFFFFF;
    file->disk_sectors = 0;

    // Allocate memory for file data (round up to pages)
    uint32_t pages_needed = (size + PAGE_SIZE - 1) / PAGE_SIZE;
    if (pages_needed == 0) pages_needed = 1;
    void* p = pmm_alloc_pages(pages_needed);
    if (!p) {
        extern uint32_t pmm_free_count(void);
        // Roll back the allocated node slot so we don't leak the node entry.
        file->in_use = 0;
        serial_write_string("FS: pmm_alloc_pages failed for file: ");
        serial_write_string(name);
        serial_write_string(" want=");
        serial_write_hex(pages_needed);
        serial_write_string(" free=");
        serial_write_hex(pmm_free_count());
        serial_write_string("\r\n");
        return 0;
    }
    file->data = (uint8_t*)p;
    if (file->data) {
        memset(file->data, 0, pages_needed * PAGE_SIZE);
        file->allocated_size = pages_needed * PAGE_SIZE;
    }

    if (parent) {
        file->parent = fs_get_index(parent);
        if (parent->child_count < FS_MAX_CHILDREN) {
            parent->children[parent->child_count++] = fs_get_index(file);
        }
    }

    return file;
}

#define FS_TOMBSTONE_NAME "$TOMBSTONES"
#define FS_TOMBSTONE_PATH_MAX 256

static int fs_delete_permanent_impl(fs_node_t* node, int record_tombstones);

static int fs_path_append_text(char* out, int max, int* len, const char* text, int uppercase) {
    while (*text) {
        char c = *text++;
        if (uppercase && c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if (*len >= max - 1) return -1;
        out[(*len)++] = c;
        out[*len] = '\0';
    }
    return 0;
}

static int fs_build_path(fs_node_t* parent, const char* leaf, char* out, int max) {
    fs_node_t* chain[64];
    int depth = 0;
    int len = 0;
    if (!parent || !leaf || !out || max < 2) return 0;
    out[0] = '\0';
    while (parent && parent->parent >= 0) {
        if (depth >= 64) return 0;
        chain[depth++] = parent;
        parent = fs_get_node(parent->parent);
    }
    for (int i = depth - 1; i >= 0; i--) {
        if (fs_path_append_text(out, max, &len, "/", 0) != 0) return 0;
        if (fs_path_append_text(out, max, &len, chain[i]->name, 0) != 0) return 0;
    }
    if (fs_path_append_text(out, max, &len, "/", 0) != 0) return 0;
    if (fs_path_append_text(out, max, &len, leaf, 1) != 0) return 0;
    return 1;
}

static fs_node_t* fs_tombstone_file(int create) {
    fs_node_t* root = fs_get_root();
    if (!root) return 0;
    fs_node_t* file = fs_find_child(root, FS_TOMBSTONE_NAME);
    if (!file && create) {
        file = fs_create_file(root, FS_TOMBSTONE_NAME, 0);
        if (file) file->permissions = FS_PERM_READ;
    }
    if (!file || file->type != FS_FILE) return 0;
    return file;
}

static int fs_tombstone_has_path(const char* path) {
    fs_node_t* file = fs_tombstone_file(0);
    if (!file || !file->data || file->size == 0) return 0;
    uint32_t path_len = (uint32_t)util_strlen(path);
    uint32_t pos = 0;
    while (pos < file->size) {
        uint32_t start = pos;
        while (pos < file->size && file->data[pos] != '\n') pos++;
        uint32_t len = pos - start;
        if (len > 0 && file->data[start + len - 1] == '\r') len--;
        if (len == path_len && memcmp(file->data + start, path, len) == 0) return 1;
        if (pos < file->size) pos++;
    }
    return 0;
}

static int fs_tombstone_add_path(const char* path) {
    if (!path || !*path) return -1;
    if (fs_tombstone_has_path(path)) return 0;
    fs_node_t* file = fs_tombstone_file(1);
    if (!file) return -1;
    uint32_t len = (uint32_t)util_strlen(path);
    if (len == 0 || len + 1 >= FS_TOMBSTONE_PATH_MAX) return -1;
    uint32_t need = file->size + len + 1;
    if (fs_ensure_capacity(file, need) != 0) return -1;
    memcpy(file->data + file->size, path, len);
    file->size = need;
    file->data[file->size - 1] = '\n';
    fs_mark_dirty(file);
    return 0;
}

// Create-or-overwrite a file with the given bytes. Used by the generated
// snapshot injectors so they never dereference fs_node_t internals — the
// struct layout is free to change without recompiling generated code.
int fs_inject_file(fs_node_t* dir, const char* name, const uint8_t* data, uint32_t size) {
    if (!dir || !name || !data) return 0;
    fs_node_t* f = fs_find_child(dir, name);
    if (f && f->data && f->allocated_size >= size) {
        memcpy(f->data, data, size);
        f->size = size;
        fs_mark_dirty(f);
        return 1;
    }
    if (f) fs_delete_permanent_impl(f, 0);
    f = fs_create_file(dir, name, size);
    if (!f || !f->data) return 0;
    memcpy(f->data, data, size);
    f->size = size;
    fs_mark_dirty(f);
    return 1;
}

// Embedded files without a disk allocation are recreated at boot. A file
// with a disk allocation is a persisted user copy or edit: never overwrite it
// with the boot snapshot. Edits become persistent through fs_mark_dirty.
int fs_inject_embedded_file(fs_node_t* dir, const char* name, const uint8_t* data, uint32_t size) {
    char embedded_path[FS_TOMBSTONE_PATH_MAX];
    if (fs_build_path(dir, name, embedded_path, sizeof(embedded_path)) &&
        fs_tombstone_has_path(embedded_path))
        return 1;
    fs_node_t* existing = fs_find_child(dir, name);
    if (existing && existing->type == FS_FILE && existing->lba_start != 0xFFFFFFFFu) {
        existing->permissions |= FS_EMBEDDED_ORIGIN;
        return 1;
    }
    if (!fs_inject_file(dir,name,data,size)) return 0;
    fs_node_t* file=fs_find_child(dir,name);
    if (!file) return 0;
    file->dirty=0;
    file->permissions |= FS_EMBEDDED | FS_EMBEDDED_ORIGIN;
    return 1;
}

// Find a child by name
fs_node_t* fs_find_child(fs_node_t* parent, const char* name) {
    if (!parent || parent->type != FS_DIRECTORY) return 0;

    for (int i = 0; i < parent->child_count; i++) {
        fs_node_t* child = fs_get_node(parent->children[i]);
        if (child && fs_strcmp(child->name, name) == 0) {
            return child;
        }
    }
    return 0;
}

// Validate that a pointer refers to a live node inside the node pool.
// This is what the syscall layer checks for FS handles handed to apps.
int fs_node_valid(const void* ptr) {
    if (!ptr) return 0;
    uintptr_t p = (uintptr_t)ptr;
    uintptr_t base = (uintptr_t)&nodes[0];
    if (p < base || p >= base + (uintptr_t)node_count * sizeof(fs_node_t)) return 0;
    if ((p - base) % sizeof(fs_node_t) != 0) return 0;
    return ((const fs_node_t*)ptr)->in_use ? 1 : 0;
}

// Resolve a '/'-separated path from the root, e.g. "/APPS/HELLO.GEXE" or
// "APPS/HELLO.GEXE". Components are case-insensitive (FS stores uppercase).
fs_node_t* fs_resolve_path(const char* path) {
    if (!path || !*path) return 0;
    fs_node_t* cur = fs_get_root();
    if (!cur) return 0;
    char comp[FS_MAX_NAME];
    while (*path) {
        while (*path == '/') path++;
        if (!*path) break;
        int i = 0;
        while (*path && *path != '/' && i < FS_MAX_NAME - 1) {
            char c = *path++;
            if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
            comp[i++] = c;
        }
        // Reject over-long components — silently truncating could resolve
        // an unrelated file that happens to share the prefix.
        if (*path && *path != '/') return 0;
        comp[i] = 0;
        fs_node_t* hit = fs_find_child(cur, comp);
        if (!hit) {
            // DOS-style implicit executable extension: an extensionless
            // final component retries with .ELF appended, so /APPS/ls
            // resolves /APPS/LS.ELF uniformly for stat/open/exec.
            int hasdot = 0;
            for (int k = 0; comp[k]; k++) if (comp[k] == '.') hasdot = 1;
            while (*path == '/') path++;
            if (!hasdot && !*path) {
                char el[FS_MAX_NAME];
                int cl = 0;
                while (comp[cl] && cl < FS_MAX_NAME - 5) { el[cl] = comp[cl]; cl++; }
                el[cl] = '.'; el[cl+1] = 'E'; el[cl+2] = 'L'; el[cl+3] = 'F'; el[cl+4] = 0;
                hit = fs_find_child(cur, el);
            }
            // Not the leaf, or no .ELF fallback — resolution failed.
            while (*path == '/') path++;
            if (!hit) return 0;
        }
        cur = hit;
    }
    return cur;
}

// Resolve the parent directory of `path` and copy the final component into
// leaf_out (uppercased). Used by create-if-missing paths.
fs_node_t* fs_resolve_parent(const char* path, char* leaf_out, int leaf_max) {
    if (!path || !leaf_out) return 0;
    const char* last = path;
    for (const char* p = path; *p; p++) {
        if (*p == '/' && p[1]) last = p + 1;
    }
    int i = 0;
    while (last[i] && i < leaf_max - 1) {
        char c = last[i];
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        leaf_out[i++] = c;
    }
    leaf_out[i] = 0;
    if (!leaf_out[0]) return 0;
    // Reject names that would truncate in the FS namespace — a silently
    // renamed file can't be found again under the name the caller asked for.
    if (last[i]) return 0;

    if (last == path) return fs_get_root();   // no directory component
    // Resolve the directory prefix.
    int dirlen = (int)(last - path);
    if (dirlen > 0 && path[dirlen - 1] == '/') dirlen--;
    char dirbuf[96];
    if (dirlen <= 0 || dirlen >= (int)sizeof(dirbuf)) return 0;
    memcpy(dirbuf, path, (uint32_t)dirlen);
    dirbuf[dirlen] = 0;
    fs_node_t* dir = fs_resolve_path(dirbuf);
    if (!dir || dir->type != FS_DIRECTORY) return 0;
    return dir;
}

// Grow a file's backing buffer so at least `need` bytes fit. Preserves
// existing content. Returns 0 on success, -1 on failure.
int fs_ensure_capacity(fs_node_t* file, uint32_t need) {
    if (!file || file->type != FS_FILE) return -1;
    if (need <= file->allocated_size) return 0;
    // A single file may not consume the whole disk/pmm (16MB image, 128MB RAM).
    if (need > 16 * 1024 * 1024) return -1;
    uint32_t pages = (need + PAGE_SIZE - 1) / PAGE_SIZE;
    void* p = pmm_alloc_pages(pages);
    if (!p) return -1;
    memset(p, 0, pages * PAGE_SIZE);
    if (file->data && file->size) memcpy(p, file->data, file->size);
    if (file->data) pmm_free_pages(file->data, file->allocated_size / PAGE_SIZE);
    file->data = (uint8_t*)p;
    file->allocated_size = pages * PAGE_SIZE;
    return 0;
}

// List directory contents
int fs_list_dir(fs_node_t* dir, fs_node_t** out_nodes, int max) {
    if (!dir || dir->type != FS_DIRECTORY || !out_nodes) return 0;

    int count = 0;
    for (int i = 0; i < dir->child_count && count < max; i++) {
        fs_node_t* child = fs_get_node(dir->children[i]);
        if (child && child->in_use) {
            out_nodes[count++] = child;
        }
    }
    return count;
}

// Initialize filesystem with sample directory tree
void fs_init(void) {
    node_count = 0;
    memset(nodes, 0, sizeof(nodes));

    // If a persisted filesystem image exists on disk, restore it now.
    if (fs_load_from_disk()) {
        serial_write_string("FS: restored from disk\r\n");
        // If the autottest file exists, announce it so automated tests can detect persistence
        fs_node_t* root_check = fs_get_root();
        if (root_check) {
            fs_node_t* at = fs_find_child(root_check, "AUTOTEST.TXT");
            if (at) serial_write_string("AUTOTEST_PRESENT\r\n");
        }
        // Disk may hold a truncated/invalid WALLPAPER.BMP; always re-inject the embedded BMP.
        fs_restore_snapshot();
        apps_restore_snapshot();
        // The app sandbox should always exist — POSIX apps default cwd here.
        fs_get_appdata();
        return;
    }

    // Create root directory C:
    fs_node_t* root = fs_create_dir(0, "C:");

    // --- DOCUMENTS ---
    fs_node_t* docs = fs_create_dir(root, "DOCUMENTS");
    fs_node_t* f;
    
    f = fs_create_file(docs, "README.TXT", 128);
    if (f && f->data) {
        const char* msg = "Welcome to Gemini OS!\nThis is a simple student OS.\nStability: STABLE V5\n\nEnjoy testing!";
        int i; for (i = 0; msg[i]; i++) f->data[i] = msg[i];
        f->size = i;
    }

    f = fs_create_file(docs, "NOTES.TXT", 64);
    if (f && f->data) {
        const char* msg = "Memory: 128MB\nMode: VESA 1024x768x32\nKernel: Flat Binary\n";
        int i; for (i = 0; msg[i]; i++) f->data[i] = msg[i];
        f->size = i;
    }

    f = fs_create_file(docs, "TODO.TXT", 32);
    if (f && f->data) {
        const char* msg = "- Fix Mouse\n- Add FS Save\n- Add UI Icons";
        int i; for (i = 0; msg[i]; i++) f->data[i] = msg[i];
        f->size = i;
    }

    // --- PICTURES ---
    fs_node_t* pics = fs_create_dir(root, "PICTURES");
    fs_create_file(pics, "PHOTO1.BMP", 1024);
    fs_create_file(pics, "LOGO.BMP", 512);
    fs_create_file(pics, "WALLPAPER.BMP", 2048);

    // --- PROGRAMS ---
    fs_node_t* progs = fs_create_dir(root, "PROGRAMS");
    fs_create_file(progs, "CALC.EXE", 2048);
    fs_create_file(progs, "EDIT.EXE", 4096);
    fs_create_file(progs, "PAINT.EXE", 3072);

    // --- SYSTEM ---
    fs_node_t* sys = fs_create_dir(root, "SYSTEM");
    if (sys) fs_set_permissions(sys, FS_PERM_READ);
    fs_create_file(sys, "KERNEL.SYS", 25600);
    fs_create_file(sys, "CONFIG.SYS", 256);
    fs_create_file(sys, "DRIVERS.SYS", 8192);

    // --- MUSIC ---
    fs_node_t* music = fs_create_dir(root, "MUSIC");
    fs_create_file(music, "SONG1.WAV", 44100);
    fs_create_file(music, "SONG2.WAV", 88200);

    // --- Root files ---
    fs_create_file(root, "AUTOEXEC.BAT", 64);
    fs_create_file(root, "README.TXT", 256);

    serial_write_string("FS: initialized\r\n");
    // Allow host-provided snapshot to override or add files
    fs_restore_snapshot();
    apps_restore_snapshot();
    // The app sandbox should always exist — POSIX apps default cwd here.
    fs_get_appdata();

    #if defined(GEMINI_BOOT_SELFTESTS) && GEMINI_BOOT_SELFTESTS
    // Automated test helper: create a small autottest file on first boot and persist it
    fs_node_t* autot = fs_create_file(root, "AUTOTEST.TXT", 64);
    if (autot && autot->data) {
        const char* amsg = "persist-test-v1";
        int i; for (i = 0; amsg[i] && i < 63; i++) autot->data[i] = amsg[i];
        autot->size = i;
        fs_mark_dirty(autot);
        if (fs_sync() == 0) serial_write_string("AUTOTEST_CREATED\r\n");
        else serial_write_string("AUTOTEST_CREATE_FAIL\r\n");
    }
    #endif
}

// Export filesystem over serial in a simple line-oriented format.
// Format:
// FS_EXPORT_V1\n
// FILE:<C:/PATH/TO/FILE>:<size>\n
// DATAHEX:<hex bytes (two hex chars per byte), up to 64 chars per line>\n
// ... repeated for each file ...\n
// END_EXPORT\n
void fs_export_serial(void) {
    serial_write_string("FS_EXPORT_V1\r\n");
    for (int i = 0; i < node_count; i++) {
        fs_node_t* n = &nodes[i];
        if (!n->in_use) continue;
        if (n->type != FS_FILE) continue;

        // Build path by walking parents
        char path[512]; int pidx = 0;
        // Start with root name
        fs_node_t* cur = n;
        char parts[8][FS_MAX_NAME]; int part_count = 0;
        while (cur && cur->parent != -1 && part_count < 8) {
            int len = util_strlen(cur->name);
            if (len > 0) {
                // copy name
                int j; for (j = 0; j < len && j < FS_MAX_NAME - 1; j++) parts[part_count][j] = cur->name[j];
                parts[part_count][j] = '\0';
                part_count++;
            }
            int parent_idx = cur->parent;
            if (parent_idx < 0) break;
            cur = fs_get_node(parent_idx);
        }
        // Root name — bound part_count so a deep tree can't write past
        // parts[8] on the stack.
        if (cur && cur->parent == -1 && part_count < 8) {
            int len = util_strlen(cur->name);
            if (len > FS_MAX_NAME - 1) len = FS_MAX_NAME - 1;
            for (int j = 0; j < len; j++) parts[part_count][j] = cur->name[j];
            parts[part_count][len] = '\0';
            part_count++;
        }

        // Build path string in reverse
        // Example: C:/DIR/FILE
        int pos = 0;
        for (int k = part_count - 1; k >= 0; k--) {
            int l = util_strlen(parts[k]);
            int m;
            for (m = 0; m < l && pos < (int)sizeof(path)-2; m++) path[pos++] = parts[k][m];
            if (k > 0 && pos < (int)sizeof(path)-2) { path[pos++] = '/'; }
        }
        path[pos] = '\0';

        // Header
        serial_write_string("FILE:");
        serial_write_string(path);
        serial_write_string(":");
        // print size as decimal
        char szbuf[12]; int sid = 0; unsigned int sz = n->size;
        if (sz == 0) { szbuf[sid++] = '0'; }
        else {
            unsigned int tmp = sz; char rev[12]; int rid = 0;
            while (tmp) { rev[rid++] = '0' + (tmp % 10); tmp /= 10; }
            while (rid) szbuf[sid++] = rev[--rid];
        }
        szbuf[sid] = '\0';
        serial_write_string(szbuf);
        serial_write_string("\r\n");

        // Data as hex
        serial_write_string("DATAHEX:");
        uint32_t remaining = n->size;
        uint8_t* ptr = n->data;
        int line_bytes = 0;
        for (uint32_t b = 0; b < n->size; b++) {
            serial_write_byte_hex(ptr[b]);
            line_bytes++;
            if (line_bytes >= 32) { serial_write_string("\r\n"); serial_write_string("DATAHEX:"); line_bytes = 0; }
        }
        serial_write_string("\r\n");
    }
    serial_write_string("END_EXPORT\r\n");
}

// --- Runtime disk persistence (simple fixed-slot layout) ---
// Metadata layout:
// 0..7: magic "GEMFS2\0\0"
// then FS_MAX_NODES entries of 85 bytes each:
// struct {
//   uint8_t in_use;    // 0
//   uint8_t type;      // 1
//   uint16_t name_len; // 2
//   char name[64];     // 4
//   uint32_t parent_index; // 68
//   uint32_t size;         // 72
//   uint32_t lba_start;    // 76
//   uint32_t sectors;      // 80
//   uint8_t  permissions;  // 84
// }

int fs_load_from_disk(void) {
    // Allocate buffer for metadata (FS_META_SECTORS sectors)
    uint32_t meta_bytes = FS_META_SECTORS * 512;
    uint32_t pages = (meta_bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    uint8_t* meta = (uint8_t*)pmm_alloc_pages(pages);
    if (!meta) return 0;

    // Read metadata sectors
    for (uint32_t i = 0; i < FS_META_SECTORS; i++) {
        if (ata_read_sector(FS_META_LBA + i, meta + (i * 512)) != 0) {
            pmm_free_pages(meta, pages);
            return 0;
        }
    }

    // Check magic — GEMFS2 widened name[16] to name[64]; old GEMFS1 tables
    // can't be parsed, so a mismatch drops to fresh-init + snapshot restore.
    if (!(meta[0] == 'G' && meta[1] == 'E' && meta[2] == 'M' && meta[3] == 'F' && meta[4] == 'S' && meta[5] == '2')) {
        pmm_free_pages(meta, pages);
        return 0;
    }

    // Try to load on-disk bitmap; if it fails we'll rebuild it from metadata below
    if (disk_bitmap_load() != 0) {
        // failed to read bitmap; it will be rebuilt
    }

    // Reserve node slots in the fixed array so indices match on-disk entries
    node_count = FS_MAX_NODES;
    for (int i = 0; i < FS_MAX_NODES; i++) {
        memset(&nodes[i], 0, sizeof(fs_node_t));
        nodes[i].in_use = 0;
        nodes[i].parent = -1;
        nodes[i].child_count = 0;
    }

    const uint8_t* ptr = meta + 8;
    const int ENTRY_SIZE = 85;   // GEMFS2: name[64]
    for (int i = 0; i < FS_MAX_NODES; i++) {
        const uint8_t* e = ptr + i * ENTRY_SIZE;
        uint8_t in_use = e[0];
        if (!in_use) continue;
        fs_node_t* n = &nodes[i];
        n->in_use = 1;
        n->type = e[1];
        if (!(n->type == FS_FILE || n->type == FS_DIRECTORY)) {
            // Corrupted type — drop the whole partial table so the
            // fresh-init path starts clean.
            pmm_free_pages(meta, pages);
            memset(nodes, 0, sizeof(nodes));
            node_count = 0;
            return 0;
        }
        uint16_t name_len = (uint16_t)e[2] | ((uint16_t)e[3] << 8);
        if (name_len > 0 && name_len < FS_MAX_NAME) {
            int copy_len = (name_len < FS_MAX_NAME-1) ? name_len : FS_MAX_NAME-1;
            int j;
            for (j = 0; j < copy_len; j++) n->name[j] = e[4 + j];
            n->name[copy_len] = '\0';
        } else {
            n->name[0] = '\0';
        }
        uint32_t parent = (uint32_t)e[68] | ((uint32_t)e[69] << 8) | ((uint32_t)e[70] << 16) | ((uint32_t)e[71] << 24);
        n->parent = (int)parent;
        if (!(n->parent == -1 || (n->parent >= 0 && n->parent < FS_MAX_NODES))) {
            // Corrupted parent index
            pmm_free_pages(meta, pages);
            memset(nodes, 0, sizeof(nodes));
            node_count = 0;
            return 0;
        }
        uint32_t size = (uint32_t)e[72] | ((uint32_t)e[73] << 8) | ((uint32_t)e[74] << 16) | ((uint32_t)e[75] << 24);
        n->size = size;
        uint32_t lba = (uint32_t)e[76] | ((uint32_t)e[77] << 8) | ((uint32_t)e[78] << 16) | ((uint32_t)e[79] << 24);
        uint32_t sectors = (uint32_t)e[80] | ((uint32_t)e[81] << 8) | ((uint32_t)e[82] << 16) | ((uint32_t)e[83] << 24);
        n->permissions = e[84];

        // Basic sanity checks on disk allocation to avoid huge allocations / invalid reads.
        // FS_FILE_SECTORS is the intended per-file cap.
        if (n->type == FS_DIRECTORY) {
            // Directories should not have disk data.
            sectors = 0;
            lba = 0xFFFFFFFF;
        } else {
            if (sectors == 0) sectors = 1;
            // A file written with more than FS_FILE_SECTORS sectors must not
            // make the whole filesystem unloadable — clamp to the readable
            // prefix and cap the size to match.
            if (sectors > FS_FILE_SECTORS) {
                sectors = FS_FILE_SECTORS;
                if (n->size > (uint32_t)FS_FILE_SECTORS * 512)
                    n->size = (uint32_t)FS_FILE_SECTORS * 512;
            }
            // lba of 0xFFFFFFFF, 0, or below the data region all mean "this
            // file was never written to disk" — keep its (empty) buffer and
            // skip sector reads rather than rejecting the whole filesystem.
            if (lba < FS_DATA_LBA_START) lba = 0xFFFFFFFF;
        }

        // Store disk allocation info in the node
        n->lba_start = lba;
        n->disk_sectors = sectors;

        // Allocate pages for the node data area based on sectors
        uint32_t data_bytes = (sectors == 0) ? 512 : (sectors * 512);
        uint32_t data_pages = (data_bytes + PAGE_SIZE - 1) / PAGE_SIZE;
        void* p = pmm_alloc_pages(data_pages);
        n->data = (uint8_t*)p;
        if (n->data) {
            n->allocated_size = data_pages * PAGE_SIZE;
            memset(n->data, 0, n->allocated_size);
            // Read file sectors (if any) — lba 0xFFFFFFFF means the file was
            // never written to disk and has no data to restore. Compare as
            // a difference so lba + sectors can't wrap past the check.
            if (lba != 0xFFFFFFFF && sectors <= DISK_TOTAL_SECTORS &&
                lba <= DISK_TOTAL_SECTORS - sectors) {
                for (uint32_t s = 0; s < sectors; s++) {
                    if (ata_read_sector(lba + s, n->data + s * 512) != 0) break;
                }
            }
            // The declared size must never exceed the allocated buffer —
            // corrupt metadata would otherwise turn fs_read into an OOB
            // read past the node's data pages.
            if (n->size > n->allocated_size) n->size = n->allocated_size;
        }
        n->dirty = 0;
    }

    // --- Corruption validation pass (runs before bitmap marking so
    //     quarantined runs are never marked allocated) ---

    // 1. Every file's sector run must lie inside the data region and not
    //    overlap another file's run — overlapping metadata means the last
    //    write clobbered someone else's data.
    for (int i = 0; i < node_count; i++) {
        fs_node_t* a = &nodes[i];
        if (!a->in_use || a->type != FS_FILE) continue;
        if (a->lba_start == 0xFFFFFFFF || a->disk_sectors == 0) continue;
        int bad = 0;
        if (a->lba_start < FS_DATA_LBA_START ||
            a->disk_sectors > DISK_TOTAL_SECTORS ||
            a->lba_start > DISK_TOTAL_SECTORS - a->disk_sectors) {
            bad = 1;
        } else {
            for (int j = 0; j < i; j++) {
                fs_node_t* b = &nodes[j];
                if (!b->in_use || b->type != FS_FILE) continue;
                if (b->lba_start == 0xFFFFFFFF || b->disk_sectors == 0) continue;
                uint32_t a_end = a->lba_start + a->disk_sectors;
                uint32_t b_end = b->lba_start + b->disk_sectors;
                if (a->lba_start < b_end && b->lba_start < a_end) { bad = 1; break; }
            }
        }
        if (bad) {
            // Quarantine the disk claim — keep the in-memory buffer so the
            // file still reads, but nothing here may hit the disk again.
            a->lba_start = 0xFFFFFFFF;
            a->disk_sectors = 0;
            serial_write_string("FS: quarantined overlapping/bad disk run\r\n");
        }
    }

    // 2. Parent references must point at an in-use directory, and the
    //    ancestor chain must terminate — a cycle would hang every path walk
    //    and recursive operation.
    for (int i = 0; i < node_count; i++) {
        fs_node_t* n = &nodes[i];
        if (!n->in_use || n->parent < 0) continue;
        int p = n->parent;
        if (p >= node_count || !nodes[p].in_use || nodes[p].type != FS_DIRECTORY) {
            n->parent = -1;   // orphan rather than link under a file
            continue;
        }
        // Walk the ancestor chain; reaching ourselves (or never terminating)
        // means the chain is cyclic — sever it.
        int cur = p;
        int steps = 0;
        int cyclic = 0;
        while (cur >= 0 && cur < node_count) {
            if (cur == i || steps++ > node_count) { cyclic = 1; break; }
            cur = nodes[cur].parent;
        }
        if (cyclic || cur >= node_count) {
            n->parent = -1;
            serial_write_string("FS: severed cyclic/bad parent link\r\n");
        }
    }

    // Reconcile the bitmap with node allocations: if it wasn't on disk,
    // rebuild it; either way, every node's declared run must be marked —
    // a crash between the data write and the bitmap write would otherwise
    // leave live sectors allocatable to another file.
    if (!disk_bitmap_loaded) {
        memset(disk_bitmap, 0, FS_BITMAP_SECTORS * 512);
    }
    for (int i = 0; i < node_count; i++) {
        fs_node_t* nn = &nodes[i];
        if (!nn->in_use || nn->type != FS_FILE) continue;
        if (nn->lba_start >= FS_DATA_LBA_START && nn->disk_sectors > 0) {
            uint32_t off = nn->lba_start - FS_DATA_LBA_START;
            disk_mark_run(off, nn->disk_sectors, 1);
        }
    }
    disk_bitmap_loaded = 1;

    // Rebuild child lists — skip duplicate names within a directory rather
    // than linking both (fs_find_child would resolve the wrong one).
    for (int i = 0; i < node_count; i++) {
        if (!nodes[i].in_use) continue;
        int pidx = nodes[i].parent;
        if (pidx >= 0 && pidx < node_count) {
            fs_node_t* parent = &nodes[pidx];
            if (parent->child_count >= FS_MAX_CHILDREN) continue;
            int dup = 0;
            for (uint32_t k = 0; k < parent->child_count; k++) {
                if (fs_strcmp(nodes[parent->children[k]].name, nodes[i].name) == 0) {
                    dup = 1;
                    break;
                }
            }
            if (!dup) parent->children[parent->child_count++] = i;
        }
    }

    pmm_free_pages(meta, pages);
    return 1;
}

void fs_mark_dirty(fs_node_t* file) {
    extern void gui_wallpaper_file_changed(const void *file);
    gui_wallpaper_file_changed(file);
    if (!file) return;
    file->permissions &= ~FS_EMBEDDED;
    file->dirty = 1;
}

int fs_sync(void) {
    // Prepare metadata buffer
    uint32_t meta_bytes = FS_META_SECTORS * 512;
    uint32_t pages = (meta_bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    uint8_t* meta = (uint8_t*)pmm_alloc_pages(pages);
    if (!meta) return -1;
    memset(meta, 0, pages * PAGE_SIZE);
    // Magic
    meta[0] = 'G'; meta[1] = 'E'; meta[2] = 'M'; meta[3] = 'F'; meta[4] = 'S'; meta[5] = '2';

    const int ENTRY_SIZE = 85;   // GEMFS2: name[64]
    uint8_t* ptr = meta + 8;

    // Ensure bitmap is loaded — a failed read must abort the sync rather than
    // proceed with a zeroed bitmap (which would allocate "free" sectors over
    // live file data and then persist the corruption).
    if (!disk_bitmap_loaded && disk_bitmap_load() != 0) {
        pmm_free_pages(meta, pages);
        return -1;
    }

    // First: write any dirty files to disk, allocating sectors as needed.
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (!nodes[i].in_use) continue;
        fs_node_t* n = &nodes[i];
        if (n->type != FS_FILE) continue;
        if (!n->dirty) continue;

        uint32_t sectors_needed = (n->size + 511) / 512;
        if (sectors_needed == 0) sectors_needed = 1;

        uint32_t target_offset = 0xFFFFFFFF;
        if (n->lba_start != 0xFFFFFFFF && n->lba_start >= FS_DATA_LBA_START && n->disk_sectors >= sectors_needed) {
            target_offset = n->lba_start - FS_DATA_LBA_START;
        } else {
            uint32_t found = disk_find_free_run(sectors_needed);
            if (found == 0xFFFFFFFF) {
                pmm_free_pages(meta, pages);
                return -1;
            }
            target_offset = found;
        }

        uint32_t target_lba = FS_DATA_LBA_START + target_offset;
        for (uint32_t s = 0; s < sectors_needed; s++) {
            uint8_t sector_buf[512];
            memset(sector_buf, 0, 512);
            uint32_t offset = s * 512;
            if (offset < n->size) {
                uint32_t copy = (n->size - offset) < 512 ? (n->size - offset) : 512;
                for (uint32_t k = 0; k < copy; k++) sector_buf[k] = n->data[offset + k];
            }
            
            // Retry logic for write operations
            int write_success = 0;
            for (int retry = 0; retry < 3; retry++) {
                if (ata_write_sector(target_lba + s, sector_buf) == 0) {
                    // Verify write by reading back
                    uint8_t verify_buf[512];
                    if (ata_read_sector(target_lba + s, verify_buf) == 0) {
                        int match = 1;
                        for (uint32_t k = 0; k < 512; k++) {
                            if (verify_buf[k] != sector_buf[k]) {
                                match = 0;
                                break;
                            }
                        }
                        if (match) {
                            write_success = 1;
                            break;
                        }
                    }
                }
            }
            
            if (!write_success) {
                pmm_free_pages(meta, pages);
                return -1;
            }
        }

        // Free old allocation if it changed; when the same run is reused for
        // a shrunken file, release the tail or those sectors leak forever.
        if (n->lba_start != 0xFFFFFFFF && n->lba_start >= FS_DATA_LBA_START) {
            uint32_t old_off = n->lba_start - FS_DATA_LBA_START;
            if (old_off != target_offset)
                disk_mark_run(old_off, n->disk_sectors, 0);
            else if (n->disk_sectors > sectors_needed)
                disk_mark_run(old_off + sectors_needed, n->disk_sectors - sectors_needed, 0);
        }

        // Mark new allocation in bitmap and update node
        disk_mark_run(target_offset, sectors_needed, 1);
        n->lba_start = FS_DATA_LBA_START + target_offset;
        n->disk_sectors = sectors_needed;
        n->dirty = 0;
    }

    // Persist bitmap first
    if (disk_bitmap_save() != 0) {
        pmm_free_pages(meta, pages);
        return -1;
    }

    // Now populate metadata entries (using node lba info)
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (!nodes[i].in_use) continue;
        fs_node_t* n = &nodes[i];
        if (n->permissions & FS_EMBEDDED) continue;
        uint8_t* e = ptr + i * ENTRY_SIZE;
        e[0] = 1; // in_use
        e[1] = n->type;
        uint16_t name_len = util_strlen(n->name);
        e[2] = (uint8_t)(name_len & 0xFF);
        e[3] = (uint8_t)((name_len >> 8) & 0xFF);
        int j;
        for (j = 0; j < 64; j++) e[4 + j] = (j < (int)name_len) ? n->name[j] : 0;
        uint32_t parent = (uint32_t)(n->parent < 0 ? 0xFFFFFFFF : (uint32_t)n->parent);
        e[68] = (uint8_t)(parent & 0xFF);
        e[69] = (uint8_t)((parent >> 8) & 0xFF);
        e[70] = (uint8_t)((parent >> 16) & 0xFF);
        e[71] = (uint8_t)((parent >> 24) & 0xFF);
        uint32_t size = n->size;
        e[72] = (uint8_t)(size & 0xFF);
        e[73] = (uint8_t)((size >> 8) & 0xFF);
        e[74] = (uint8_t)((size >> 16) & 0xFF);
        e[75] = (uint8_t)((size >> 24) & 0xFF);

        // 0xFFFFFFFF is the "no disk allocation" sentinel — restore treats any
        // lba below the data region as unallocated too, but write it correctly.
        uint32_t lba_to_write = (n->lba_start >= FS_DATA_LBA_START) ? n->lba_start : 0xFFFFFFFF;
        uint32_t sectors_to_write = n->disk_sectors;
        e[76] = (uint8_t)(lba_to_write & 0xFF);
        e[77] = (uint8_t)((lba_to_write >> 8) & 0xFF);
        e[78] = (uint8_t)((lba_to_write >> 16) & 0xFF);
        e[79] = (uint8_t)((lba_to_write >> 24) & 0xFF);
        e[80] = (uint8_t)(sectors_to_write & 0xFF);
        e[81] = (uint8_t)((sectors_to_write >> 8) & 0xFF);
        e[82] = (uint8_t)((sectors_to_write >> 16) & 0xFF);
        e[83] = (uint8_t)((sectors_to_write >> 24) & 0xFF);
        e[84] = n->permissions;
    }

    // Write metadata sectors to disk with verification
    for (uint32_t s = 0; s < FS_META_SECTORS; s++) {
        int write_success = 0;
        for (int retry = 0; retry < 3; retry++) {
            if (ata_write_sector(FS_META_LBA + s, meta + s * 512) == 0) {
                // Verify write by reading back
                uint8_t verify_buf[512];
                if (ata_read_sector(FS_META_LBA + s, verify_buf) == 0) {
                    int match = 1;
                    uint8_t* expected = meta + s * 512;
                    for (uint32_t k = 0; k < 512; k++) {
                        if (verify_buf[k] != expected[k]) {
                            match = 0;
                            break;
                        }
                    }
                    if (match) {
                        write_success = 1;
                        break;
                    }
                }
            }
        }
        if (!write_success) {
            pmm_free_pages(meta, pages);
            return -1;
        }
    }

    pmm_free_pages(meta, pages);
    return ata_flush_drive(0);
}

// Copy a file or directory
int fs_copy(fs_node_t* src, fs_node_t* dest_parent, const char* new_name) {
    if (!src || !dest_parent || !new_name) return -1;
    if (dest_parent->type != FS_DIRECTORY) return -1;
    if (!fs_check_permission(src, FS_PERM_READ) ||
        !fs_check_permission(dest_parent, FS_PERM_WRITE)) return -1;
    
    // Check if destination already has a file with same name
    if (fs_find_child(dest_parent, new_name)) return -1;
    
    if (src->type == FS_FILE) {
        // Create new file
        fs_node_t* dest = fs_create_file(dest_parent, new_name, src->size);
        if (!dest) return -1;
        
        // Copy file data
        if (src->data && dest->data) {
            uint32_t copy_size = (src->size < dest->allocated_size) ? src->size : dest->allocated_size;
            for (uint32_t i = 0; i < copy_size; i++) {
                dest->data[i] = src->data[i];
            }
            dest->size = src->size;
            fs_mark_dirty(dest);
        }
        return 0;
    } else if (src->type == FS_DIRECTORY) {
        // Copying a directory into itself or a descendant recurses forever.
        if (fs_node_under(dest_parent, src)) return -1;
        // Create new directory
        fs_node_t* dest = fs_create_dir(dest_parent, new_name);
        if (!dest) return -1;
        
        // Recursively copy all children
        fs_node_t* children[FS_MAX_CHILDREN];
        int count = fs_list_dir(src, children, FS_MAX_CHILDREN);
        for (int i = 0; i < count; i++) {
            if (fs_copy(children[i], dest, children[i]->name) != 0) {
                // Remove the partial copy if a child could not be copied.
                fs_delete_permanent(dest);
                return -1;
            }
        }
        return 0;
    }
    return -1;
}

// Move/rename a file or directory
int fs_move(fs_node_t* src, fs_node_t* dest_parent, const char* new_name) {
    if (!src || !dest_parent || !new_name || !*new_name ||
        util_strlen(new_name) >= FS_MAX_NAME) return -1;
    if (dest_parent->type != FS_DIRECTORY) return -1;
    // The root cannot be moved, and a directory cannot be moved into itself
    // or one of its own descendants — that creates a parent cycle and makes
    // later recursive walks (copy/delete) loop unboundedly.
    if (src->parent < 0) return -1;
    fs_node_t* source_parent = fs_get_node(src->parent);
    if (!source_parent || !fs_check_permission(src, FS_PERM_WRITE) ||
        !fs_check_permission(source_parent, FS_PERM_WRITE) ||
        !fs_check_permission(dest_parent, FS_PERM_WRITE)) return -1;
    if (fs_node_under(dest_parent, src)) return -1;
    // Renaming within the same parent does not consume another child slot.
    if (dest_parent != source_parent &&
        dest_parent->child_count >= FS_MAX_CHILDREN) return -1;

    // Check if destination already has a file with same name
    if (fs_find_child(dest_parent, new_name)) return -1;

    // Remove from old parent's child list. Corrupt or inconsistent metadata
    // must fail the move rather than orphaning the node from its parent.
    int found = 0;
    int src_index = fs_get_index(src);
    for (int i = 0; i < source_parent->child_count; i++) {
        if (source_parent->children[i] == src_index) {
            found = 1;
            for (int j = i; j < source_parent->child_count - 1; j++) {
                source_parent->children[j] = source_parent->children[j + 1];
            }
            source_parent->child_count--;
            break;
        }
    }
    if (!found) return -1;
    
    // Update name and parent
    fs_strcpy(src->name, new_name, FS_MAX_NAME);
    src->parent = fs_get_index(dest_parent);
    
    // Add to new parent's child list
    if (dest_parent->child_count < FS_MAX_CHILDREN) {
        dest_parent->children[dest_parent->child_count++] = fs_get_index(src);
    }
    
    return 0;
}

// Delete a file or directory
static int fs_delete_permanent_impl(fs_node_t* node, int record_tombstones) {
    if (!node) return -1;
    if (node->parent < 0) return -1;   // never delete the root

    char tombstone_path[FS_TOMBSTONE_PATH_MAX];
    int add_tombstone = 0;
    if (record_tombstones && node->type == FS_FILE &&
        (node->permissions & FS_EMBEDDED_ORIGIN)) {
        fs_node_t* parent = fs_get_node(node->parent);
        fs_node_t* root = fs_get_root();
        fs_node_t* recycle = root ? fs_find_child(root, "$RECYCLE") : 0;
        if (parent && !(recycle && fs_node_under(node, recycle)) &&
            fs_build_path(parent, node->name, tombstone_path, sizeof(tombstone_path)))
            add_tombstone = 1;
    }

    if (node->type == FS_DIRECTORY) {
        // First delete all children recursively
        fs_node_t* children[FS_MAX_CHILDREN];
        int count = fs_list_dir(node, children, FS_MAX_CHILDREN);
        for (int i = 0; i < count; i++) {
            if (fs_delete_permanent_impl(children[i], record_tombstones) != 0) {
                return -1;
            }
        }
    }
    
    // Free disk sectors if file
    if (node->type == FS_FILE && node->lba_start != 0xFFFFFFFF && node->disk_sectors > 0) {
        uint32_t offset = node->lba_start - FS_DATA_LBA_START;
        disk_mark_run(offset, node->disk_sectors, 0);
    }
    
    // Free memory
    if (node->data) {
        uint32_t pages = (node->allocated_size + PAGE_SIZE - 1) / PAGE_SIZE;
        pmm_free_pages(node->data, pages);
        node->data = 0;
    }
    
    // Remove from parent's child list
    if (node->parent >= 0) {
        fs_node_t* parent = fs_get_node(node->parent);
        if (parent) {
            for (int i = 0; i < parent->child_count; i++) {
                if (parent->children[i] == fs_get_index(node)) {
                    // Remove from array
                    for (int j = i; j < parent->child_count - 1; j++) {
                        parent->children[j] = parent->children[j + 1];
                    }
                    parent->child_count--;
                    break;
                }
            }
        }
    }
    
    // Mark node as free — then detach it from any process using it as cwd.
    node->in_use = 0;
    node->parent = -1;
    node->child_count = 0;
    {
        extern void process_invalidate_cwd(fs_node_t* node);
        process_invalidate_cwd(node);
    }

    if (add_tombstone)
        fs_tombstone_add_path(tombstone_path);

    return 0;
}

int fs_delete_permanent(fs_node_t* node) {
    return fs_delete_permanent_impl(node, 1);
}

// Get or create the recycle bin directory
fs_node_t* fs_get_recycle_bin(void) {
    fs_node_t* root = fs_get_root();
    fs_node_t* recycle = fs_find_child(root, "$RECYCLE");
    if (!recycle) {
        recycle = fs_create_dir(root, "$RECYCLE");
    }
    return recycle;
}

static uint32_t fs_count_origin_paths(fs_node_t* node) {
    if (!node) return 0;
    if (node->type == FS_FILE)
        return (node->permissions & FS_EMBEDDED_ORIGIN) ? 1 : 0;
    if (node->type != FS_DIRECTORY) return 0;
    uint32_t total = 0;
    fs_node_t* children[FS_MAX_CHILDREN];
    int count = fs_list_dir(node, children, FS_MAX_CHILDREN);
    for (int i = 0; i < count; i++)
        total += fs_count_origin_paths(children[i]);
    return total;
}

static int fs_collect_origin_paths(fs_node_t* node, char* out, uint32_t max, uint32_t* used) {
    if (!node || !out || !used) return -1;
    if (node->type == FS_FILE) {
        if (!(node->permissions & FS_EMBEDDED_ORIGIN)) return 0;
        if (*used >= max) return -1;
        fs_node_t* parent = fs_get_node(node->parent);
        if (!parent) return -1;
        char* slot = out + (*used * FS_TOMBSTONE_PATH_MAX);
        if (!fs_build_path(parent, node->name, slot, FS_TOMBSTONE_PATH_MAX)) return -1;
        (*used)++;
        return 0;
    }
    if (node->type != FS_DIRECTORY) return 0;
    fs_node_t* children[FS_MAX_CHILDREN];
    int count = fs_list_dir(node, children, FS_MAX_CHILDREN);
    for (int i = 0; i < count; i++) {
        if (fs_collect_origin_paths(children[i], out, max, used) != 0) return -1;
    }
    return 0;
}

static void fs_mark_embedded_copy_dirty(fs_node_t* node) {
    if (!node) return;
    if (node->type == FS_FILE) {
        if (node->permissions & FS_EMBEDDED) fs_mark_dirty(node);
        return;
    }
    if (node->type != FS_DIRECTORY) return;
    fs_node_t* children[FS_MAX_CHILDREN];
    int count = fs_list_dir(node, children, FS_MAX_CHILDREN);
    for (int i = 0; i < count; i++)
        fs_mark_embedded_copy_dirty(children[i]);
}

// Delete a file or directory (moves to recycle bin)
int fs_delete(fs_node_t* node) {
    if (!node) return -1;
    if (!fs_check_permission(node, FS_PERM_WRITE)) return -1;

    // Never delete the root or the recycle bin itself
    if (node->parent < 0) return -1;
    if (node->type == FS_DIRECTORY) {
        fs_node_t* recycle = fs_get_recycle_bin();
        if (node == recycle) return -1;
    }
    
    fs_node_t* recycle = fs_get_recycle_bin();
    if (!recycle) return -1;
    
    // Generate unique name for recycled item
    char new_name[FS_MAX_NAME];
    util_strlcpy(new_name, node->name, FS_MAX_NAME);
    
    // Check if name already exists in recycle bin, add suffix if needed
    int suffix = 1;
    while (fs_find_child(recycle, new_name)) {
        char temp[FS_MAX_NAME];
        util_itoa(suffix, temp, FS_MAX_NAME - 1);
        util_strlcpy(new_name, node->name, FS_MAX_NAME - util_strlen(temp) - 1);
        util_strlcat(new_name, "_", FS_MAX_NAME);
        util_strlcat(new_name, temp, FS_MAX_NAME);
        suffix++;
        if (suffix > 999) return -1;
    }
    
    uint32_t tombstone_count = fs_count_origin_paths(node);
    char* tombstone_paths = 0;
    uint32_t tombstone_pages = 0;
    uint32_t collected = 0;
    if (tombstone_count) {
        uint32_t bytes = tombstone_count * FS_TOMBSTONE_PATH_MAX;
        tombstone_pages = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
        tombstone_paths = (char*)pmm_alloc_pages(tombstone_pages);
        if (!tombstone_paths) return -1;
        if (fs_collect_origin_paths(node, tombstone_paths, tombstone_count, &collected) != 0 ||
            collected != tombstone_count) {
            pmm_free_pages(tombstone_paths, tombstone_pages);
            return -1;
        }
    }

    int moved = fs_move(node, recycle, new_name);
    if (moved == 0 && tombstone_paths) {
        for (uint32_t i = 0; i < collected; i++)
            fs_tombstone_add_path(tombstone_paths + i * FS_TOMBSTONE_PATH_MAX);
        fs_mark_embedded_copy_dirty(node);
    }
    if (tombstone_paths) pmm_free_pages(tombstone_paths, tombstone_pages);
    return moved;
}

// Empty the recycle bin (permanently delete all items in it)
int fs_empty_recycle_bin(void) {
    fs_node_t* recycle = fs_get_recycle_bin();
    if (!recycle) return -1;
    
    fs_node_t* children[FS_MAX_CHILDREN];
    int count = fs_list_dir(recycle, children, FS_MAX_CHILDREN);
    
    for (int i = 0; i < count; i++) {
        if (fs_delete_permanent(children[i]) != 0) {
            return -1;
        }
    }
    
    return 0;
}

// Permission management
void fs_set_permissions(fs_node_t* node, uint8_t permissions) {
    if (node) {
        node->permissions = permissions;
        node->dirty = 1;
    }
}

uint8_t fs_get_permissions(fs_node_t* node) {
    return node ? node->permissions : 0;
}

int fs_check_permission(fs_node_t* node, uint8_t permission) {
    if (!node) return 0;
    // Unset permissions mean full access (legacy nodes created before permission bits).
    if ((node->permissions & (FS_PERM_READ | FS_PERM_WRITE)) == 0) return 1;
    return (node->permissions & permission) != 0;
}

// File system integrity checks
int fs_check_integrity(void) {
    int errors = 0;
    
    // Check for orphaned nodes (in_use but parent doesn't reference them)
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (!nodes[i].in_use) continue;
        
        // Skip root node
        if (nodes[i].parent == -1 && i != 0) {
            // Orphaned node
            errors++;
        }
        
        // Check if parent exists and references this node
        if (nodes[i].parent >= 0) {
            fs_node_t* parent = fs_get_node(nodes[i].parent);
            if (!parent || !parent->in_use) {
                errors++;
            } else {
                // Check if parent has this node in children list
                int found = 0;
                for (int j = 0; j < parent->child_count; j++) {
                    if (parent->children[j] == i) {
                        found = 1;
                        break;
                    }
                }
                if (!found) errors++;
            }
        }
        
        // Check child references
        if (nodes[i].type == FS_DIRECTORY) {
            for (int j = 0; j < nodes[i].child_count; j++) {
                int child_idx = nodes[i].children[j];
                if (child_idx < 0 || child_idx >= FS_MAX_NODES) {
                    errors++;
                } else if (!nodes[child_idx].in_use) {
                    errors++;
                } else if (nodes[child_idx].parent != i) {
                    errors++;
                }
            }
        }
    }
    
    return (errors == 0) ? 0 : -1;
}

int fs_repair_metadata(void) {
    int repaired = 0;
    
    // Fix orphaned nodes by setting parent to root
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (!nodes[i].in_use) continue;
        
        if (nodes[i].parent == -1 && i != 0) {
            nodes[i].parent = 0;
            // Add to root's children if not already there
            fs_node_t* root = fs_get_root();
            if (root && root->child_count < FS_MAX_CHILDREN) {
                int found = 0;
                for (int j = 0; j < root->child_count; j++) {
                    if (root->children[j] == i) {
                        found = 1;
                        break;
                    }
                }
                if (!found) {
                    root->children[root->child_count++] = i;
                    repaired++;
                }
            }
        }
    }
    
    // Fix missing child references
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (!nodes[i].in_use || nodes[i].type != FS_DIRECTORY) continue;
        
        for (int j = 0; j < nodes[i].child_count; j++) {
            int child_idx = nodes[i].children[j];
            if (child_idx < 0 || child_idx >= FS_MAX_NODES || !nodes[child_idx].in_use) {
                // Remove invalid child reference
                for (int k = j; k < nodes[i].child_count - 1; k++) {
                    nodes[i].children[k] = nodes[i].children[k + 1];
                }
                nodes[i].child_count--;
                j--;
                repaired++;
            } else if (nodes[child_idx].parent != i) {
                // Fix parent reference
                nodes[child_idx].parent = i;
                repaired++;
            }
        }
    }
    
    // Mark filesystem dirty so changes are saved
    if (repaired > 0) {
        fs_mark_dirty(fs_get_root());
    }
    
    return (repaired == 0) ? 0 : 1;
}

int fs_recover_from_corruption(void) {
    // Attempt to recover from filesystem corruption
    // This includes reloading metadata from disk and repairing inconsistencies
    
    // First, try to repair metadata
    int repair_result = fs_repair_metadata();
    
    // If repair failed, try reloading from disk
    if (repair_result != 0) {
        // Reload disk bitmap
        if (disk_bitmap_load() == 0) {
            // Rebuild bitmap from node allocations
            memset(disk_bitmap, 0, FS_BITMAP_SECTORS * 512);
            for (int i = 0; i < FS_MAX_NODES; i++) {
                if (!nodes[i].in_use) continue;
                if (nodes[i].type == FS_FILE && nodes[i].lba_start != 0xFFFFFFFF && nodes[i].disk_sectors > 0) {
                    uint32_t offset = nodes[i].lba_start - FS_DATA_LBA_START;
                    disk_mark_run(offset, nodes[i].disk_sectors, 1);
                }
            }
        }
    }
    
    // Run integrity check again
    if (fs_check_integrity() != 0) {
        fs_repair_metadata();
    }
    
    // Sync to disk after recovery
    fs_sync();
    
    return 0;
}

// File type detection
int fs_get_file_type(fs_node_t* node) {
    if (!node || node->type != FS_FILE) return FILE_TYPE_UNKNOWN;
    
    // Check file extension
    int len = util_strlen(node->name);
    if (len < 4) return FILE_TYPE_UNKNOWN;
    
    // Check for .bmp extension
    if (node->name[len-4] == '.' && 
        (node->name[len-3] == 'b' || node->name[len-3] == 'B') &&
        (node->name[len-2] == 'm' || node->name[len-2] == 'M') &&
        (node->name[len-1] == 'p' || node->name[len-1] == 'P')) {
        return FILE_TYPE_BMP;
    }
    
    // Check for .txt extension
    if (node->name[len-4] == '.' && 
        (node->name[len-3] == 't' || node->name[len-3] == 'T') &&
        (node->name[len-2] == 'x' || node->name[len-2] == 'X') &&
        (node->name[len-1] == 't' || node->name[len-1] == 'T')) {
        return FILE_TYPE_TEXT;
    }
    
    // Check for .exe extension
    if (node->name[len-4] == '.' &&
        (node->name[len-3] == 'e' || node->name[len-3] == 'E') &&
        (node->name[len-2] == 'x' || node->name[len-2] == 'X') &&
        (node->name[len-1] == 'e' || node->name[len-1] == 'E')) {
        return FILE_TYPE_EXECUTABLE;
    }

    // Check for .wasm extension (5 chars incl. dot — needs len >= 5)
    if (len >= 5 && node->name[len-5] == '.' &&
        (node->name[len-4] == 'w' || node->name[len-4] == 'W') &&
        (node->name[len-3] == 'a' || node->name[len-3] == 'A') &&
        (node->name[len-2] == 's' || node->name[len-2] == 'S') &&
        (node->name[len-1] == 'm' || node->name[len-1] == 'M')) {
        return FILE_TYPE_WASM;
    }

    // Check for BMP magic number if data is available
    if (node->data && node->size >= 2) {
        if (node->data[0] == 'B' && node->data[1] == 'M') {
            return FILE_TYPE_BMP;
        }
    }
    
    // Default to text for files without specific extensions
    return FILE_TYPE_TEXT;
}

const char* fs_get_file_type_name(int type) {
    switch (type) {
        case FILE_TYPE_TEXT: return "Text";
        case FILE_TYPE_BMP: return "Image";
        case FILE_TYPE_EXECUTABLE: return "Executable";
        case FILE_TYPE_WASM: return "WebAssembly";
        default: return "Unknown";
    }
}
