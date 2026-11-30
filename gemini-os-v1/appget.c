// appget.c — runtime delivery of third-party .GEXE apps.
// Downloads a URL via the existing HTTP(S) client, validates the payload
// as a .GEXE, writes it into /APPS, and persists it to disk (fs_sync).

#include "appget.h"
#include "http.h"
#include "fs.h"
#include "gemini_exe.h"
#include "network.h"
#include "util.h"

extern void serial_write_string(const char* s);
extern void serial_write_hex(uint32_t n);
extern void terminal_print(window_t* win, const char* s);

enum { MODE_FILE = 0, MODE_LIST, MODE_RESOLVE };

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
static void appget_extract_tar(const uint8_t* data, uint32_t length) {
    fs_node_t* root = fs_get_root();
    if (!root) { appget_out("no filesystem"); return; }
    fs_node_t* apps = fs_find_child(root, "APPS");
    if (!apps) apps = fs_create_dir(root, "APPS");
    if (!apps) { appget_out("cannot create /APPS"); return; }

    uint32_t off = 0;
    int installed = 0, skipped = 0;
    while (off + 512 <= length) {
        const uint8_t* h = data + off;
        if (!h[0]) break;                       // end-of-archive block
        uint32_t size = appget_oct(h + 124, 12);
        char type = (char)h[156];
        uint32_t body = (size + 511u) & ~511u;
        if (off + 512 + size > length) break;   // truncated member

        char name[16];
        if ((type == '0' || type == 0) &&
            appget_member_name((const char*)h, name, sizeof(name))) {
            fs_node_t* old = fs_find_child(apps, name);
            if (old) fs_delete_permanent(old);
            fs_node_t* f = fs_create_file(apps, name, size);
            if (f && f->data) {
                memcpy(f->data, h + 512, size);
                f->size = size;
                fs_mark_dirty(f);
                if (appget_name_is_elf(name) && !gemini_exe_is_valid(f)) {
                    fs_delete_permanent(f);
                    appget_out("  rejected invalid ELF member");
                    skipped++;
                } else {
                    appget_out("  + /APPS/");
                    appget_out(name);
                    installed++;
                }
            } else {
                skipped++;
            }
        } else if (type != '5') {               // dirs are implicit (flat)
            skipped++;
        }
        off += 512 + body;
    }

    fs_sync();
    {
        char msg[64]; int i = 0;
        const char* a = "pkg done: ";
        while (a[i]) { msg[i] = a[i]; i++; }
        util_itoa(installed, msg + i, (int)sizeof(msg) - i);
        appget_out(msg);
        if (skipped) appget_out("  (some members skipped)");
    }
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
            while (s < nl && *s != ' ' && *s != '\t' && i + 1 < sizeof(line))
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
        }
        return;
    }
    appget.retry = 0;

    if (mode == MODE_LIST) { appget_index_list(data, length); return; }
    if (mode == MODE_RESOLVE) { appget_index_resolved(data, length); return; }

    // MODE_FILE: tar package or single .GEXE
    if (appget_is_tar(data, length)) { appget_extract_tar(data, length); return; }

    fs_node_t* root = fs_get_root();
    if (!root) { appget_out("no filesystem"); return; }

    fs_node_t* apps = fs_find_child(root, "APPS");
    if (!apps) apps = fs_create_dir(root, "APPS");
    if (!apps) { appget_out("cannot create /APPS"); return; }

    // Overwrite-safe: drop any stale copy, then create at the right size.
    fs_node_t* old = fs_find_child(apps, appget.dest_name);
    if (old) fs_delete_permanent(old);

    fs_node_t* f = fs_create_file(apps, appget.dest_name, length);
    if (!f || !f->data) { appget_out("cannot create file"); return; }

    memcpy(f->data, data, length);
    f->size = length;
    fs_mark_dirty(f);

    // Validate before keeping it: bad/malformed payloads never reach /APPS.
    if (!gemini_exe_is_valid(f)) {
        fs_delete_permanent(f);
        fs_sync();
        appget_out("rejected: not a valid .GEXE");
        return;
    }

    fs_sync();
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
    if (!url || !*url) return -1;
    // Same policy as installs: https everywhere, http only on private nets.
    if (util_strncmp(url, "https://", 8) != 0 &&
        !appget_url_host_is_private(url)) return -1;
    uint32_t i = 0;
    while (url[i] && i + 1 < sizeof(appget_repo)) { appget_repo[i] = url[i]; i++; }
    while (i && appget_repo[i - 1] == '/') i--;   // strip trailing slashes
    appget_repo[i] = 0;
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
