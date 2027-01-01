// appget.c — runtime delivery of third-party .GEXE apps.
// Downloads a URL via the existing HTTP(S) client, validates the payload
// as a .GEXE, writes it into /APPS, and persists it to disk (fs_sync).

#include "appget.h"
#include "package_verify.h"
#include "app_store.h"
#include "desktop_polish.h"
#include "http.h"
#include "fs.h"
#include "gemini_exe.h"
#include "network.h"
#include "util.h"

extern void serial_write_string(const char* s);
extern void serial_write_hex(uint32_t n);
extern void terminal_print(window_t* win, const char* s);

enum { MODE_FILE = 0, MODE_LIST, MODE_RESOLVE, MODE_STORE_INDEX, MODE_STORE_FILE };

typedef struct {
    uint8_t    active;
    uint8_t    mode;              // MODE_*
    window_t*  term;              // optional terminal for status output
    char       dest_name[48];     // filename inside /APPS
    char       pkg_name[32];      // MODE_RESOLVE: package being looked up
    // Retry state: a fetch that fails transiently (e.g. the peer closes a
    // fresh connection before answering) is retried once after a short
    // delay, driven by appget_tick(). Covers INDEX + package fetches alike.
    uint8_t    retry;             // 0=none, 1=armed, 2=waiting
    uint8_t    retry_mode;        // MODE_* of the fetch to redo
    uint32_t   retry_at;          // timer_ticks deadline
    char       retry_url[192];
    char       retry_name[48];
    char       retry_pkg[32];     // MODE_RESOLVE pkg_name to restore
} appget_state_t;

static appget_state_t appget;

static void appget_name_from_url(const char* url, char* out, uint32_t out_len);

// Repo base URL. Private/LAN hosts are allowed over plain HTTP by the same
// rule as direct installs; public hosts must be https://.
static char appget_repo[96] = "http://10.0.2.2:8000";

static void appget_out(const char* s) {
    serial_write_string("APPGET: ");
    serial_write_string(s);
    serial_write_string("\r\n");
    // The terminal may have been closed mid-download — validate the handle.
    if (appget.term && gui_validate_window(appget.term)) {
        terminal_print(appget.term, s);
        terminal_print(appget.term, "\n");
    }
}

// ---- tar (USTAR) package extraction ----

static int appget_is_tar(const uint8_t* d, uint32_t n) {
    return n > 512 && d[257] == 'u' && d[258] == 's' && d[259] == 't' &&
           d[260] == 'a' && d[261] == 'r';
}

static uint32_t appget_oct(const uint8_t* p, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; i++) {
        if (p[i] < '0' || p[i] > '7') break;
        v = v * 8 + (uint32_t)(p[i] - '0');
    }
    return v;
}

// Map a tar member name to an /APPS-safe filename: basename only, uppercase,
// A-Z 0-9 . _ - only, 15 chars max. Returns 0 if unusable.
static int appget_member_name(const char* raw, char* out, uint32_t out_len) {
    const char* base = raw;
    for (const char* p = raw; *p; p++) {
        if ((*p == '/' || *p == '\\') && p[1]) base = p + 1;
        if (*p == '.' && p[1] == '.' && (p[2] == '/' || p[2] == '\\' || !p[2]))
            return 0;                       // .. traversal — reject
    }
    uint32_t i = 0;
    while (base[i] && i + 1 < out_len && i < 15) {
        char ch = base[i];
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        int ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                 ch == '.' || ch == '_' || ch == '-';
        out[i] = ok ? ch : '_';
        i++;
    }
    out[i] = 0;
    return i > 0;
}

static int appget_name_is_elf(const char* name) {
    uint32_t n = util_strlen(name);
    return n > 4 && name[n - 4] == '.' && name[n - 3] == 'E' &&
           name[n - 2] == 'L' && name[n - 1] == 'F';
}

// Extract a USTAR payload into /APPS. Regular files only; paths are flattened
// to basenames. .ELF members are validated like direct installs.
static int appget_manifest_ok(const uint8_t* data, uint32_t length) {
    // The first USTAR member is NAME.PKG, with NAME, VERSION and optional
    // REQUIRES lines. Dependencies must already exist in /APPS.
    if (length < 1024 || (data[156] != '0' && data[156] != 0)) return 0;
    char raw[101], name[16];
    memcpy(raw, data, 100); raw[100] = 0;
    if (!appget_member_name(raw, name, sizeof(name))) return 0;
    unsigned namelen = util_strlen(name);
    if (namelen < 5 || util_strcmp(name + namelen - 4, ".PKG")) return 0;
    uint32_t n = appget_oct(data + 124, 12);
    if (!n || n > 4096 || n > length - 512) return 0;
    const uint8_t* p = data + 512; const uint8_t* end = p + n;
    int have_name = 0, have_version = 0;
    while (p < end) {
        const uint8_t* line = p;
        while (p < end && *p != '\n') ++p;
        const uint8_t* stop = p;
        if (p < end) ++p;
        if (stop > line && stop[-1] == '\r') --stop;
        unsigned len = (unsigned)(stop - line);
        if (len > 5 && !memcmp(line, "NAME ", 5)) have_name = 1;
        else if (len > 8 && !memcmp(line, "VERSION ", 8)) have_version = 1;
        else if (len > 9 && !memcmp(line, "REQUIRES ", 9)) {
            char dep[16], input[16];
            if (len - 9 >= sizeof(input)) return 0;
            memcpy(input, line + 9, len - 9); input[len - 9] = 0;
            if (!appget_member_name(input, dep, sizeof(dep)) ||
                !fs_find_child(fs_find_child(fs_get_root(), "APPS"), dep)) return 0;
        } else return 0;
    }
    return have_name && have_version;
}

static void appget_extract_tar(const uint8_t* data, uint32_t length) {
    // Validate the complete archive before changing the filesystem. Existing
    // files are never replaced by an unattended package installation.
    fs_node_t* apps = fs_find_child(fs_get_root(), "APPS");
    if (!apps || apps->type != FS_DIRECTORY) { appget_out("cannot find /APPS"); return; }
    struct member { char name[16]; uint32_t offset, size; } members[64];
    unsigned count = 0;
    uint32_t off = 0;
    while (off <= length && length - off >= 512) {
        const uint8_t* h = data + off;
        if (!h[0]) break;
        if (memcmp(h + 257, "ustar", 5)) { appget_out("invalid tar header"); return; }
        uint32_t checksum = 0;
        for (unsigned j = 0; j < 512; ++j)
            checksum += j >= 148 && j < 156 ? 32u : h[j];
        if (checksum != appget_oct(h + 148, 8)) { appget_out("invalid tar checksum"); return; }
        uint32_t size = appget_oct(h + 124, 12);
        if (size > length - off - 512 || size > FS_FILE_SECTORS * 512u) {
            appget_out("invalid tar member size"); return;
        }
        uint32_t body = (size + 511u) & ~511u;
        if (body > length - off - 512) { appget_out("truncated tar"); return; }
        char type = (char)h[156];
        if (type == '0' || type == 0) {
            char raw[101], name[16];
            memcpy(raw, h, 100); raw[100] = 0;
            if (count >= 64 || !appget_member_name(raw, name, sizeof(name)) ||
                fs_find_child(apps, name)) {
                appget_out("package name conflict or invalid member"); return;
            }
            for (unsigned j = 0; j < count; ++j)
                if (!util_strcmp(members[j].name, name)) {
                    appget_out("duplicate package member"); return;
                }
            if (appget_name_is_elf(name) ||
                (util_strlen(name) > 5 && !util_strcmp(name + util_strlen(name) - 5, ".GEXE"))) {
                fs_node_t candidate = {0};
                candidate.type = FS_FILE; candidate.data = (uint8_t*)(h + 512); candidate.size = size;
                if (!gemini_exe_is_valid(&candidate)) { appget_out("invalid executable member"); return; }
            }
            util_strlcpy(members[count].name, name, sizeof(members[count].name));
            members[count].offset = off + 512; members[count].size = size; ++count;
        } else if (type != '5') { appget_out("unsupported tar member"); return; }
        off += 512 + body;
    }
    if (!count || off > length || length - off < 512) { appget_out("incomplete tar"); return; }
    fs_node_t* created[64];
    unsigned made = 0;
    for (; made < count; ++made) {
        struct member* m = &members[made];
        fs_node_t* f = fs_create_file(apps, m->name, m->size);
        if (!f) break;
        created[made] = f;
        if (m->size) memcpy(f->data, data + m->offset, m->size);
        fs_mark_dirty(f);
    }
    if (made != count) {
        while (made) fs_delete_permanent(created[--made]);
        appget_out("package allocation failed; changes rolled back"); return;
    }
    if (fs_sync() != 0) { appget_out("package installed in memory; disk sync failed"); return; }
    appget_out("package installed -> /APPS/");
}

// ---- INDEX handling ----

// INDEX lines: "<name> <file> <description...>"; '#' starts a comment.
// Returns the file field for `pkg`, or 0.
static const char* appget_index_find(const uint8_t* data, uint32_t length,
                                     const char* pkg, char* file_out,
                                     uint32_t file_len) {
    uint32_t plen = util_strlen(pkg);
    const char* p = (const char*)data;
    const char* end = p + length;
    while (p < end) {
        const char* nl = p;
        while (nl < end && *nl != '\n') nl++;
        const char* s = p;
        while (s < nl && (*s == ' ' || *s == '\t' || *s == '\r')) s++;
        if (s >= nl || *s == '#') { p = nl + 1; continue; }
        const char* f0 = s;
        while (s < nl && *s != ' ' && *s != '\t' && *s != '\r') s++;
        uint32_t n0 = (uint32_t)(s - f0);
        if (n0 == plen) {
            uint32_t i;
            for (i = 0; i < n0; i++) {
                char a = f0[i], b = pkg[i];
                if (a >= 'a' && a <= 'z') a = (char)(a - 'a' + 'A');
                if (b >= 'a' && b <= 'z') b = (char)(b - 'a' + 'A');
                if (a != b) break;
            }
            if (i == n0) {
                while (s < nl && (*s == ' ' || *s == '\t')) s++;
                const char* f1 = s;
                while (s < nl && *s != ' ' && *s != '\t' && *s != '\r') s++;
                uint32_t n1 = (uint32_t)(s - f1);
                if (n1 && n1 < file_len) {
                    memcpy(file_out, f1, n1);
                    file_out[n1] = 0;
                    return file_out;
                }
                return 0;
            }
        }
        p = nl + 1;
    }
    return 0;
}

static void appget_index_list(const uint8_t* data, uint32_t length) {
    const char* p = (const char*)data;
    const char* end = p + length;
    int shown = 0;
    while (p < end) {
        const char* nl = p;
        while (nl < end && *nl != '\n') nl++;
        const char* s = p;
        while (s < nl && (*s == ' ' || *s == '\t' || *s == '\r')) s++;
        if (s < nl && *s != '#') {
            // "name file desc" -> print "name — desc"
            char line[128]; uint32_t i = 0;
            // Reserve 4 bytes: the " - " separator and terminating NUL
            // are written unconditionally after this loop - without the
            // headroom a maximum-length name overflows line[].
            while (s < nl && *s != ' ' && *s != '\t' && i + 4 < sizeof(line))
                line[i++] = *s++;
            line[i++] = ' '; line[i++] = '-'; line[i++] = ' ';
            while (s < nl && (*s == ' ' || *s == '\t')) s++;
            while (s < nl && *s != ' ' && *s != '\t') s++;   // skip file field
            while (s < nl && (*s == ' ' || *s == '\t')) s++;
            while (s < nl && i + 1 < sizeof(line)) line[i++] = *s++;
            line[i] = 0;
            if (i > 3) { appget_out(line); shown++; }
        }
        p = nl + 1;
    }
    if (!shown) appget_out("index empty");
}

static void appget_callback(const uint8_t* data, uint32_t length,
                            uint32_t status, void* user_data);

static int appget_start_fetch(const char* url, const char* name,
                              window_t* term, uint8_t mode) {
    util_memset(&appget, 0, sizeof(appget));
    appget.active = 1;
    appget.mode = mode;
    appget.term = term;
    if (name && *name)
        memcpy(appget.dest_name, name, util_strlen(name) + 1);
    if (http_fetch(url, appget_callback, 0) != 0) {
        appget.active = 0;
        return -1;
    }
    return 0;
}

#include "app_store_backend.inc"

// Store entries are signed GPK packages containing a manifest and one executable.
static void appget_store_package(const uint8_t* data, uint32_t length) {
    const uint8_t* payload = 0;
    uint32_t size = 0;
    if (!package_verify(data, length, &payload, &size) ||
        !appget_is_tar(payload, size) || !appget_manifest_ok(payload, size)) {
        store_report("Package signature or manifest rejected."); return;
    }
    uint32_t off = 0, body_offset = 0, body_size = 0;
    char executable[16] = {0};
    for (unsigned member = 0; member < 2; ++member) {
        if (off > size || size - off < 512) {
            store_report("Truncated package."); return;
        }
        const uint8_t* h = payload + off;
        uint32_t sum = 0;
        for (unsigned j = 0; j < 512; ++j) sum += j >= 148 && j < 156 ? 32u : h[j];
        if (memcmp(h + 257, "ustar", 5) || (h[156] != '0' && h[156] != 0) ||
            sum != appget_oct(h + 148, 8)) {
            store_report("Invalid package member."); return;
        }
        uint32_t n = appget_oct(h + 124, 12);
        if (n > size - off - 512 || n > FS_FILE_SECTORS * 512u) {
            store_report("Invalid package size."); return;
        }
        uint32_t padded = (n + 511u) & ~511u;
        if (padded > size - off - 512) { store_report("Truncated package."); return; }
        if (member == 1) {
            char raw[101], expected[16];
            memcpy(raw, h, 100); raw[100] = 0;
            if (!appget_member_name(raw, executable, sizeof(executable)) ||
                !store_supported_file(executable) ||
                !appget_member_name(appget.dest_name, expected, sizeof(expected))) {
                store_report("Invalid executable name."); return;
            }
            unsigned stem = 0;
            while (expected[stem] && expected[stem] != '.') ++stem;
            if (!expected[stem] || memcmp(executable, expected, stem) ||
                executable[stem] != '.') {
                store_report("Package name does not match catalog."); return;
            }
            body_offset = off + 512; body_size = n;
        }
        off += 512 + padded;
    }
    if (off > size || size - off < 512 || payload[off] != 0) {
        store_report("Store package must contain one executable."); return;
    }
    char version[25];
    if (!store_manifest_version(payload, size, version)) {
        store_report("Store versions must contain one to four numeric components."); return;
    }
    store_save_download(executable, payload + body_offset, body_size, version);
}

static void appget_index_resolved(const uint8_t* data, uint32_t length) {
    char file[64];
    if (!appget_index_find(data, length, appget.pkg_name, file, sizeof(file))) {
        appget_out("package not in index");
        return;
    }
    char url[192];
    uint32_t i = 0;
    const char* r = appget_repo;
    while (r[i] && i + 1 < sizeof(url)) { url[i] = r[i]; i++; }
    if (i && url[i - 1] != '/' && i + 1 < sizeof(url)) url[i++] = '/';
    uint32_t j = 0;
    while (file[j] && i + 1 < sizeof(url)) url[i++] = file[j++];
    url[i] = 0;

    // dest name comes from the file basename (sanitized by the file path);
    // .GPK/.TAR payloads unpack into /APPS via the tar path instead.
    char base[48];
    appget_name_from_url(url, base, sizeof(base));
    for (i = 0; base[i]; i++) {
        if (base[i] >= 'a' && base[i] <= 'z') base[i] = (char)(base[i] - 'a' + 'A');
    }
    appget_out("resolved -> ");
    appget_out(url);
    window_t* term = appget.term;
    if (appget_start_fetch(url, base, term, MODE_FILE) != 0) {
        appget_out("package fetch failed to start");
        return;
    }
    // Arm a one-shot retry in case the package fetch dies transiently.
    appget.retry = 1;
    appget.retry_mode = MODE_FILE;
    memcpy(appget.retry_url, url, util_strlen(url) + 1);
    memcpy(appget.retry_name, base, util_strlen(base) + 1);
}

static void appget_callback(const uint8_t* data, uint32_t length,
                            uint32_t status, void* user_data) {
    (void)user_data;
    uint8_t mode = appget.mode;
    appget.active = 0;

    if (status != 200 || !data || length == 0) {
        if (appget.retry == 1) {
            extern volatile uint32_t timer_ticks;
            appget.retry = 2;
            appget.retry_at = timer_ticks + 150;  // let the peer/socket settle
            appget.active = 1;
            appget_out("retrying package fetch");
        } else {
            appget.retry = 0;
            appget_out("download failed");
            if (mode == MODE_STORE_INDEX || mode == MODE_STORE_FILE)
                store_report("Download failed. Check the repository and try again.");
        }
        return;
    }
    appget.retry = 0;

    if (mode == MODE_STORE_INDEX) { store_read_catalog(data, length); return; }
    if (mode == MODE_STORE_FILE) { appget_store_package(data, length); store_update_requested = 0; return; }
    if (mode == MODE_LIST) { appget_index_list(data, length); return; }
    if (mode == MODE_RESOLVE) { appget_index_resolved(data, length); return; }

    // MODE_FILE: tar package or single .GEXE
    if (length >= 4 && !memcmp(data, "GPK1", 4)) {
        const uint8_t* payload = 0; uint32_t size = 0;
        if (!package_verify(data, length, &payload, &size) || !appget_is_tar(payload, size)) {
            appget_out("package signature rejected"); return;
        }
        if (!appget_manifest_ok(payload, size)) {
            appget_out("package manifest or dependencies rejected"); return;
        }
        appget_extract_tar(payload, size); return;
    }
    if (appget_is_tar(data, length)) {
        appget_out("unsigned archive rejected; use a signed GPK1 package"); return;
    }

    fs_node_t* root = fs_get_root();
    if (!root) { appget_out("no filesystem"); return; }

    fs_node_t* apps = fs_find_child(root, "APPS");
    if (!apps) apps = fs_create_dir(root, "APPS");
    if (!apps) { appget_out("cannot create /APPS"); return; }

    // Validate before creating a file and refuse silent replacement.
    fs_node_t candidate = {0};
    candidate.type = FS_FILE; candidate.data = (uint8_t*)data; candidate.size = length;
    if (!gemini_exe_is_valid(&candidate)) { appget_out("rejected invalid executable"); return; }
    if (fs_find_child(apps, appget.dest_name)) {
        appget_out("destination exists; remove it before installing"); return;
    }
    fs_node_t* f = fs_create_file(apps, appget.dest_name, length);
    if (!f || !f->data) { appget_out("cannot create file"); return; }
    memcpy(f->data, data, length);
    f->size = length;
    fs_mark_dirty(f);
    if (fs_sync() != 0) { appget_out("installed in memory; disk sync failed"); return; }
    appget_out("installed -> /APPS/");
    appget_out(appget.dest_name);
}

// Derive a filename from a URL path (basename, stripped of query string).
static void appget_name_from_url(const char* url, char* out, uint32_t out_len) {
    const char* base = url;
    for (const char* p = url; *p; p++) {
        if (*p == '/' && p[1]) base = p + 1;
    }
    uint32_t i = 0;
    while (base[i] && base[i] != '?' && base[i] != '#' && i + 1 < out_len) {
        out[i] = base[i];
        i++;
    }
    out[i] = 0;
}

// Plaintext HTTP is acceptable only when the destination is a private/LAN or
// loopback address (e.g. QEMU's 10.0.2.x host NAT) — traffic never leaves the
// local network. Public installs must use HTTPS or a MITM can feed us a
// malicious executable.
static int appget_url_host_is_private(const char* url) {
    const char* host = url;
    if (util_strncmp(host, "http://", 7) == 0) host += 7;
    else return 0;
    // Isolate the host portion — the URL may carry :port and /path.
    char hostbuf[64];
    uint32_t i = 0;
    while (host[i] && host[i] != ':' && host[i] != '/' && i + 1 < sizeof(hostbuf)) {
        hostbuf[i] = host[i];
        i++;
    }
    hostbuf[i] = 0;
    uint32_t ip = 0;
    if (!network_parse_ip(hostbuf, &ip)) return 0;   // hostname, not an IP literal
    uint8_t a = (uint8_t)(ip >> 24), b = (uint8_t)(ip >> 16);
    if (a == 10 || a == 127) return 1;                          // 10/8, 127/8
    if (a == 172 && b >= 16 && b <= 31) return 1;               // 172.16/12
    if (a == 192 && b == 168) return 1;                         // 192.168/16
    if (a == 169 && b == 254) return 1;                         // link-local
    return 0;
}

int app_install_from_url(const char* url, const char* name, window_t* term) {
    if (appget.active) return -2;
    if (!network_is_ready()) return -3;
    if (!url || !*url) return -1;
    // Installed files become runnable executables — plaintext HTTP to a public
    // host gives a MITM a code-execution path, so require HTTPS there.
    if (util_strncmp(url, "https://", 8) != 0 &&
        !appget_url_host_is_private(url)) {
        if (term) terminal_print(term, "install requires https:// for public hosts\n");
        return -1;
    }

    char fname[48];
    if (name && *name) {
        uint32_t i = 0;
        while (name[i] && i + 1 < sizeof(fname)) { fname[i] = name[i]; i++; }
        fname[i] = 0;
    } else {
        appget_name_from_url(url, fname, sizeof(fname));
    }
    if (!fname[0]) return -1;

    // FS convention: names are uppercase, no path separators or odd chars.
    for (uint32_t i = 0; fname[i]; i++) {
        char ch = fname[i];
        if (ch >= 'a' && ch <= 'z') { fname[i] = (char)(ch - 'a' + 'A'); continue; }
        int ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                 ch == '.' || ch == '_' || ch == '-';
        if (!ok) fname[i] = '_';
    }
    if (!fname[0]) return -1;
    // FS names cap at FS_MAX_NAME-1 chars; the fs layer truncates longer
    // names silently, which would make `run <name>` miss. Reject instead.
    if (util_strlen(fname) > 15) return -1;

    return appget_start_fetch(url, fname, term, MODE_FILE);
}

int app_install_busy(void) {
    return (appget.active || appget.retry == 2) ? 1 : 0;
}

// Poll hook — drive a deferred retry. Called from the kernel main loop.
void appget_tick(void) {
    if (appget.retry != 2) return;
    extern volatile uint32_t timer_ticks;
    if ((int32_t)(timer_ticks - appget.retry_at) < 0) return;
    char url[192], name[48], pkg[32];
    uint8_t mode = appget.retry_mode;
    memcpy(url, appget.retry_url, sizeof(url));
    memcpy(name, appget.retry_name, sizeof(name));
    memcpy(pkg, appget.retry_pkg, sizeof(pkg));
    window_t* term = appget.term;
    if (appget_start_fetch(url, name[0] ? name : 0, term, mode) != 0) {
        appget_out("package retry failed to start");
        return;
    }
    if (mode == MODE_RESOLVE)
        memcpy(appget.pkg_name, pkg, sizeof(appget.pkg_name));
    // retry stays 0 in the fresh state — a second failure just reports
}

// ---- repo index API ----

const char* app_get_repo(void) { return appget_repo; }

int app_set_repo(const char* url) {
    if (appget.active && (appget.mode == MODE_STORE_INDEX || appget.mode == MODE_STORE_FILE)) return -1;
    if (!url || !*url) return -1;
    // Same policy as installs: https everywhere, http only on private nets.
    if (util_strncmp(url, "https://", 8) != 0 &&
        !appget_url_host_is_private(url)) return -1;
    uint32_t i = 0;
    while (url[i] && i + 1 < sizeof(appget_repo)) { appget_repo[i] = url[i]; i++; }
    while (i && appget_repo[i - 1] == '/') i--;   // strip trailing slashes
    appget_repo[i] = 0;
    store_catalog_count = 0;
    store_report("Repository changed. Refresh the catalog.");
    return 0;
}

// Fetch <repo>/INDEX and print the catalog (name — description).
int app_pkg_list(window_t* term) {
    if (appget.active) return -2;
    if (!network_is_ready()) return -3;
    char url[192];
    uint32_t i = 0;
    const char* r = appget_repo;
    while (r[i] && i + 6 < sizeof(url)) { url[i] = r[i]; i++; }
    const char* t = "/INDEX";
    uint32_t j = 0;
    while (t[j] && i + 1 < sizeof(url)) url[i++] = t[j++];
    url[i] = 0;
    int rc = appget_start_fetch(url, 0, term, MODE_LIST);
    if (rc == 0) {
        appget.retry = 1;
        appget.retry_mode = MODE_LIST;
        memcpy(appget.retry_url, url, util_strlen(url) + 1);
    }
    return rc;
}

// Fetch <repo>/INDEX, resolve `name` -> file, install it. Returns the usual
// codes; the second fetch runs through the same callback machinery.
int app_install_pkg(const char* name, window_t* term) {
    if (appget.active) return -2;
    if (!network_is_ready()) return -3;
    if (!name || !*name) return -1;

    char url[192];
    uint32_t i = 0;
    const char* r = appget_repo;
    while (r[i] && i + 6 < sizeof(url)) { url[i] = r[i]; i++; }
    const char* t = "/INDEX";
    uint32_t j = 0;
    while (t[j] && i + 1 < sizeof(url)) url[i++] = t[j++];
    url[i] = 0;

    int rc = appget_start_fetch(url, 0, term, MODE_RESOLVE);
    if (rc == 0) {
        uint32_t k = 0;
        while (name[k] && k + 1 < sizeof(appget.pkg_name)) {
            appget.pkg_name[k] = name[k];
            k++;
        }
        appget.pkg_name[k] = 0;
        appget.active = 1;
        appget.retry = 1;
        appget.retry_mode = MODE_RESOLVE;
        memcpy(appget.retry_url, url, util_strlen(url) + 1);
        memcpy(appget.retry_pkg, appget.pkg_name, sizeof(appget.retry_pkg));
    }
    return rc;
}
