#include "syscall.h"
#include "dhcp.h"
#include "gui.h"
#include "pmm.h"
#include "fs.h"
#include "util.h"
#include "process.h"
#include "paging.h"
#ifdef NETWORK_ENABLED
#include "tcp.h"
#include "udp.h"
#include "dns.h"
#include "network.h"
#include "ethernet.h"
#include "sdk/include/gemini/netdiag.h"
#include "vesa.h"
#include "tls.h"
#include "signal.h"
#include "speaker.h"
#endif

extern uint32_t timer_ticks;

static void app_id_name(const process_t* p, char name[33]) {
    static const char hex[] = "0123456789ABCDEF";
    for (unsigned i = 0; i < 16; ++i) {
        name[i * 2] = hex[p->app_id[i] >> 4];
        name[i * 2 + 1] = hex[p->app_id[i] & 15];
    }
    name[32] = 0;
}

// Check both paths and handles, including inherited descriptors.
int user_fs_access(process_t* cur, fs_node_t* node) {
    if (!node) return 0;
    if (!cur || !cur->is_user) return 1;
    fs_node_t* root = fs_get_root();
    fs_node_t* priv = root ? fs_find_child(root, "APPPRIVATE") : 0;
    if (!priv || !fs_node_under(node, priv)) return 1;
    if (!cur->app_id_valid || node == priv) return 0;
    char name[33]; app_id_name(cur, name);
    fs_node_t* own = fs_find_child(priv, name);
    return own && fs_node_under(node, own);
}
fs_node_t* user_fs_node_from_handle(uint32_t handle) {
    fs_node_t* n = fs_node_from_handle(handle);
    return user_fs_access(process_get_current(), n) ? n : 0;
}
int user_fs_can_write(process_t* cur, fs_node_t* n) {
    if (!user_fs_access(cur, n)) return 0;
    fs_node_t* appdata = fs_get_appdata();
    if (appdata && fs_node_under(n, appdata)) return 1;
    fs_node_t* root = fs_get_root();
    fs_node_t* priv = root ? fs_find_child(root, "APPPRIVATE") : 0;
    return cur && cur->app_id_valid && priv && n != priv && fs_node_under(n, priv);
}
int user_fs_protected_root(fs_node_t* n) {
    fs_node_t* root = fs_get_root();
    fs_node_t* priv = root ? fs_find_child(root, "APPPRIVATE") : 0;
    return n == fs_get_appdata() || n == priv || (priv && n && n->parent == fs_get_index(priv));
}

typedef void* (*syscall_handler_t)(uint32_t, uint32_t, uint32_t, uint32_t);

// A ring-3 caller may only use window handles it created itself; kernel
// callers are trusted and can use any handle.
static int syscall_window_owned(registers_t* regs, window_t* w) {
    if ((regs->cs & 3) != 3) return 1;
    process_t* cur = process_get_current();
    return cur && w->owner_pid == cur->pid;
}

// Copy a user path into a kernel buffer; rejects truncation (a path that
// fills the buffer could otherwise resolve a wrong prefix silently).
int fetch_user_path(char* dst, const char* src, uint32_t maxlen) {
    int n = copy_string_from_user(dst, src, maxlen);
    if (n < 0 || n >= (int)maxlen - 1) return -1;
    return 0;
}

// Resolve a path relative to the process cwd (absolute paths start at root).
// Handles "." and ".." components via the fs parent index.
fs_node_t* resolve_user_path(process_t* cur, const char* path) {
    fs_node_t* node;
    if (path[0] == '/') {
        node = fs_get_root();
    } else {
        // Ring-3 default cwd is the /APPDATA sandbox, not root.
        node = cur->cwd ? cur->cwd : fs_get_appdata();
        if (!node) node = fs_get_root();
    }
    if (!node) return 0;
    while (*path) {
        while (*path == '/') path++;
        if (!*path) break;
        char comp[FS_MAX_NAME];
        int i = 0;
        while (*path && *path != '/' && i < FS_MAX_NAME - 1) {
            char c = *path++;
            if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
            comp[i++] = c;
        }
        comp[i] = 0;
        if (*path && *path != '/') return 0;  // over-long component
        if (!comp[0] || (comp[0] == '.' && !comp[1])) continue;          // "." / empty
        if (comp[0] == '.' && comp[1] == '.' && !comp[2]) {              // ".."
            if (node->parent >= 0) {
                node = fs_get_node(node->parent);
                if (!node) return 0;
            }
            continue;
        }
        if (node->type != FS_DIRECTORY) return 0;
        fs_node_t* hit = fs_find_child(node, comp);
        if (!hit) {
            // DOS-style implicit executable extension at the leaf:
            // extensionless "ls" retries as "LS.ELF" so stat/open/exec
            // all resolve uniformly (bash stats PATH candidates first).
            int hasdot = 0;
            for (int k = 0; comp[k]; k++) if (comp[k] == '.') hasdot = 1;
            while (*path == '/') path++;
            if (!hasdot && !*path) {
                char el[FS_MAX_NAME];
                int cl = 0;
                while (comp[cl] && cl < FS_MAX_NAME - 5) { el[cl] = comp[cl]; cl++; }
                el[cl] = '.'; el[cl+1] = 'E'; el[cl+2] = 'L'; el[cl+3] = 'F'; el[cl+4] = 0;
                hit = fs_find_child(node, el);
            }
            if (!hit) return 0;
        }
        node = hit;
    }
    return user_fs_access(cur, node) ? node : 0;
}

// Resolve the parent dir of `path` (cwd-relative) and split the leaf name
// into leaf_out. Returns NULL on failure.
fs_node_t* resolve_user_parent(process_t* cur, const char* path,
                               char* leaf_out, int leaf_max) {
    // Find the last '/' - everything before it is the parent path.
    const char* last = path;
    for (const char* p = path; *p; p++) if (*p == '/') last = p + 1;
    int leaf_len = 0;
    while (last[leaf_len] && leaf_len < leaf_max - 1) {
        char c = last[leaf_len];
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        leaf_out[leaf_len++] = c;
    }
    leaf_out[leaf_len] = 0;
    if (!leaf_len || last[leaf_len]) return 0;   // empty or over-long leaf
    // "." and ".." are not real names; other dotfiles (.taskrc) are fine.
    if (leaf_out[0] == '.' &&
        (!leaf_out[1] || (leaf_out[1] == '.' && !leaf_out[2]))) return 0;
    if (last == path) {
        // No slash: parent is cwd (defaulting to /APPDATA, not root).
        fs_node_t* d = cur->cwd ? cur->cwd : fs_get_appdata();
        if (!d) d = fs_get_root();
        return (d && d->type == FS_DIRECTORY) ? d : 0;
    }
    // "/x": parent is the root (dirpart would be empty).
    if (last == path + 1 && path[0] == '/') return fs_get_root();
    // Copy the parent part (without trailing slash) and resolve it.
    char dirpart[120];
    uint32_t plen = (uint32_t)(last - path - 1);
    if (plen >= sizeof(dirpart)) return 0;
    memcpy(dirpart, path, plen);
    dirpart[plen] = 0;
    fs_node_t* dir = resolve_user_path(cur, dirpart);
    return (dir && dir->type == FS_DIRECTORY) ? dir : 0;
}

// ---------------- anonymous pipes ----------------
#define MAX_PIPES 8
#define PIPE_BUFSZ 4096
typedef struct {
    uint8_t  in_use;
    uint8_t  r_ends;           // open read-end fd count
    uint8_t  w_ends;           // open write-end fd count
    uint32_t head, tail;       // monotonic indices mod PIPE_BUFSZ
    uint8_t  buf[PIPE_BUFSZ];
} kpipe_t;
static kpipe_t pipes[MAX_PIPES];

#ifdef NETWORK_ENABLED
// One in-flight DNS lookup at a time (the dns.c engine is single-pending).
// The SYS_SOCK_DNS caller retries until state != 1.
static volatile uint8_t sock_dns_state = 0;   // 0 idle, 1 querying, 2 done, 3 failed
static uint32_t sock_dns_result_ip = 0;
static int32_t diag_ping_owner = -1;
static uint32_t sock_dns_start = 0;
static void sock_dns_cb(uint32_t ip, const char* hostname) {
    (void)hostname;
    sock_dns_result_ip = ip;
    sock_dns_state = ip ? 2 : 3;
}

// Listening sockets owned by process fds. A listener holds a tcp.c listener
// plus a small queue of connections accepted at the TCP layer that the app
// has not yet accept()ed. Queue entries are generation-tagged conn handles.
#define SOCK_MAX_LISTEN   4
#define SOCK_PENDING_MAX  4
typedef struct {
    uint8_t  in_use;
    uint32_t owner_pid;
    int      tcp_listener_id;                    // listeners[] slot in tcp.c
    uint16_t port;                               // host byte order
    uint32_t pending[SOCK_PENDING_MAX];
    int      npending;
} sock_listen_t;
static sock_listen_t sock_listeners[SOCK_MAX_LISTEN];

static void sock_accept_cb(int conn_id, int event, void* user) {
    sock_listen_t* sl = (sock_listen_t*)user;
    if (!sl->in_use) { tcp_close(conn_id); return; }
    if (event != TCP_EVENT_CONNECTED) return;
    if (sl->npending >= SOCK_PENDING_MAX) { tcp_close(conn_id); return; }
    sl->pending[sl->npending++] = tcp_conn_tag(conn_id);
}

static void sock_listen_release(int slot) {
    sock_listen_t* sl = &sock_listeners[slot];
    if (!sl->in_use) return;
    tcp_unlisten(sl->tcp_listener_id);
    for (int i = 0; i < sl->npending; i++) {
        int cid = tcp_conn_from_tag(sl->pending[i]);
        if (cid >= 0) tcp_close(cid);
    }
    memset(sl, 0, sizeof(*sl));
}

// TLS-wrapped socket (SYS_SOCK_TLS_CONNECT). BearSSL has exactly one client
// context, so one TLS fd exists system-wide; a second tls_wrap fails -EBUSY.
// Ciphertext flows: tcp conn on_data -> tls_receive -> BearSSL -> on_data
// (plaintext) -> this ring, drained by SYS_SOCK_RECV.
#define TLS_SOCK_RX 16384
static struct {
    uint8_t  in_use;
    uint8_t  eof;                 // peer closed / conn died / tls error
    uint32_t conn_tag;            // tcp tag of the owning fd
    uint32_t owner_pid;
    uint16_t head, tail;          // plaintext ring
    uint8_t  rx[TLS_SOCK_RX];
} tsock;

// tcp -> BearSSL (ciphertext in)
static void tsock_on_cipher_data(int conn_id, const uint8_t* data,
                                 uint16_t length, void* user) {
    (void)conn_id; (void)user;
    tls_receive(data, length);
}
static void tsock_on_cipher_event(int conn_id, int event, void* user) {
    (void)conn_id; (void)user;
    if (event == TCP_EVENT_CONNECTED) return;
    tsock.eof = 1;
    if (tls_is_active()) tls_disconnect();
}
// BearSSL -> ring (plaintext out)
static void tsock_on_plain(const uint8_t* data, uint16_t length, void* user) {
    (void)user;
    for (uint16_t i = 0; i < length; i++) {
        uint16_t next = (uint16_t)((tsock.tail + 1) % TLS_SOCK_RX);
        if (next == tsock.head) {           // ring full - app must drain
            serial_write_string("TLS: sock rx ring full, dropping\r\n");
            return;
        }
        tsock.rx[tsock.tail] = data[i];
        tsock.tail = next;
    }
}
static void tsock_on_tls_event(int event, void* user) {
    (void)user;
    if (event == TLS_EVENT_ERROR || event == TLS_EVENT_CLOSED) tsock.eof = 1;
}
static void tsock_release(proc_fd_t* fd) {
    if (tsock.in_use && tsock.conn_tag == fd->node_handle) {
        if (tls_is_active()) tls_disconnect();
        tsock.in_use = 0;
    }
    int cid = tcp_conn_from_tag(fd->node_handle);
    if (cid >= 0) {
        tcp_set_callbacks(cid, NULL, NULL, NULL);
        tcp_close(cid);
    }
    fd->is_tls = 0;
}

// UDP datagram sockets - each slot owns one bound port and a small ring of
// received datagrams queued by the UDP dispatch handler.
#define SOCK_UDP_MAX   4
#define SOCK_UDP_QLEN  4
#define SOCK_UDP_BUFSZ 1024
typedef struct { uint32_t ip; uint16_t port; uint16_t len; uint8_t data[SOCK_UDP_BUFSZ]; } sock_udp_dgram_t;
typedef struct {
    uint8_t  in_use;
    uint32_t owner_pid;
    uint16_t port;                               // host byte order
    int      head, tail;                         // ring indices mod QLEN
    sock_udp_dgram_t q[SOCK_UDP_QLEN];
} sock_udp_t;
static sock_udp_t sock_udp[SOCK_UDP_MAX];

static void sock_udp_rx(const uint8_t* data, uint16_t len, uint32_t src_ip,
                        uint16_t src_port, uint16_t dst_port) {
    for (int i = 0; i < SOCK_UDP_MAX; i++) {
        sock_udp_t* u = &sock_udp[i];
        if (!u->in_use || u->port != dst_port) continue;
        int next = (u->head + 1) % SOCK_UDP_QLEN;
        if (next == u->tail) u->tail = (u->tail + 1) % SOCK_UDP_QLEN;  // drop oldest
        sock_udp_dgram_t* d = &u->q[u->head];
        d->ip = src_ip;
        d->port = src_port;
        d->len = (len < SOCK_UDP_BUFSZ) ? len : SOCK_UDP_BUFSZ;
        memcpy(d->data, data, d->len);
        u->head = next;
        return;
    }
}

static void sock_udp_release(int slot) {
    sock_udp_t* u = &sock_udp[slot];
    if (!u->in_use) return;
    udp_register_handler(u->port, NULL);
    memset(u, 0, sizeof(*u));
}
#endif

static uint32_t pipe_bytes(kpipe_t* p) { return p->head - p->tail; }
static uint32_t pipe_space(kpipe_t* p) { return PIPE_BUFSZ - pipe_bytes(p); }

// Release one fd entry - decrements pipe end-counts, frees empty pipes.
// Mirror of posix_fd_release for copied fd tables (fork, thread create):
// a copied entry must bump the pipe end counts it will later release.
void posix_fd_dup(proc_fd_t* fd) {
    if (fd->in_use && fd->is_pipe && fd->node_handle < MAX_PIPES) {
        kpipe_t* p = &pipes[fd->node_handle];
        if (fd->pipe_write) p->w_ends++; else p->r_ends++;
    }
}

// Called by SYS_CLOSE and proc_close_all_fds.
void posix_fd_release(proc_fd_t* fd) {
    if (fd->is_pipe && fd->node_handle < MAX_PIPES) {
        kpipe_t* p = &pipes[fd->node_handle];
        if (fd->pipe_write) { if (p->w_ends) p->w_ends--; }
        else                { if (p->r_ends) p->r_ends--; }
        if (!p->r_ends && !p->w_ends) p->in_use = 0;
    }
#ifdef NETWORK_ENABLED
    if (fd->is_socket && fd->socket_listener) {
        int slot = (int)fd->node_handle - 1;
        if (slot >= 0 && slot < SOCK_MAX_LISTEN) sock_listen_release(slot);
    } else if (fd->is_socket && fd->sock_dgram) {
        int slot = (int)fd->node_handle - 1;
        if (slot >= 0 && slot < SOCK_UDP_MAX) sock_udp_release(slot);
    } else if (fd->is_socket) {
        if (fd->is_tls) {
            tsock_release(fd);
        } else {
            int cid = tcp_conn_from_tag(fd->node_handle);
            if (cid >= 0) tcp_close(cid);
        }
    }
#endif
    // Clear EVERY flag - a reused slot must not inherit stale
    // is_console/append/accmode state that would misroute later I/O.
    memset(fd, 0, sizeof(*fd));
}

// ---- Shared fd/path implementations -------------------------------------
// Extracted from the syscall cases below so the Linux int-0x80 personality
// (linux.c) can reuse them verbatim.

// Pipe helpers for the Linux personality (linux.c) - mirrors the SYS_PIPE
// case: allocate a kpipe, bump end refcounts on dup, wire up an fd entry.
int posix_pipe_alloc(void) {
    for (int i = 0; i < MAX_PIPES; i++) {
        if (!pipes[i].in_use) {
            memset(&pipes[i], 0, sizeof(pipes[i]));
            pipes[i].in_use = 1;
            pipes[i].r_ends = 1;
            pipes[i].w_ends = 1;
            return i;
        }
    }
    return -1;
}

void posix_pipe_setup(proc_fd_t* fd, int pipe_id, int is_write) {
    memset(fd, 0, sizeof(*fd));
    fd->in_use = 1;
    fd->is_pipe = 1;
    fd->pipe_write = (uint8_t)is_write;
    fd->node_handle = (uint32_t)pipe_id;
}

void posix_pipe_dup_ref(uint32_t handle, int is_write) {
    if (handle >= MAX_PIPES) return;
    kpipe_t* p = &pipes[handle];
    if (is_write) p->w_ends++; else p->r_ends++;
}

int32_t sysimp_read(process_t* cur, uint32_t arg1, uint32_t arg2, uint32_t arg3) {
    // arg1 = fd, arg2 = user buf, arg3 = len.
    // fd 0 -> console stdin ring (blocking via caller-side retry);
    // file fds -> node read at fd offset, offset advanced.
    // Returns -EAGAIN (-11) when the console has no input ready.
    if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) return -1;
    proc_fd_t* fd = &cur->fd_table[arg1];
    if (!fd->in_use) return -1;
    if (arg3 == 0) return 0;
    if (fd->is_pipe) {
        if (fd->pipe_write) return -1;                          // -EBADF
        if (fd->node_handle >= MAX_PIPES) return -1;
        kpipe_t* p = &pipes[fd->node_handle];
        if (!p->in_use) return -1;
        uint32_t avail = pipe_bytes(p);
        if (!avail) return p->w_ends ? (uint32_t)-11 : 0;       // EAGAIN / EOF
        uint32_t i = 0;
        for (; i < arg3 && pipe_bytes(p); i++) {
            uint8_t c = p->buf[p->tail % PIPE_BUFSZ];
            p->tail++;
            if (!copy_to_user((void*)(arg2 + i), &c, 1)) break;
        }
        return i;
    }
    if (fd->is_console) {
        if (arg1 != 0) return -1;                             // stdout/err not readable
        if (cur->stdin_eof) return 0;                         // console destroyed: EOF
        process_set_stdin_owner(cur->pid);                    // first read claims console
        if (process_stdin_owner() != cur->pid) return -11;
        uint32_t i = 0;
        int c;
        while (i < arg3 && (c = posix_stdin_pop()) != 0) {
            if (!copy_to_user((void*)(arg2 + i), &c, 1)) break;
            i++;
        }
        return i ? i : (uint32_t)-11;                         // -EAGAIN
    }
    if (fd->accmode == 1) return -9;                          // O_WRONLY -EBADF
    fs_node_t* file = user_fs_node_from_handle(fd->node_handle);
    if (!file || file->type != FS_FILE) return -1;
    if (!file->data) return -1;
    if (!fs_check_permission(file, FS_PERM_READ)) return -1;
    uint32_t avail = (fd->offset < file->size) ? file->size - fd->offset : 0;
    uint32_t n = arg3 < avail ? arg3 : avail;
    if (n == 0) return 0;                                     // EOF
    if (!copy_to_user((void*)arg2, file->data + fd->offset, n)) return -1;
    fd->offset += n;
    return n;
}

int32_t sysimp_write(process_t* cur, uint32_t arg1, uint32_t arg2, uint32_t arg3) {
    // arg1 = fd, arg2 = user buf, arg3 = len.
    // fd 1/2 -> serial console; file fds -> node write at fd offset.
    if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) return -1;
    proc_fd_t* fd = &cur->fd_table[arg1];
    if (!fd->in_use) return -1;
    if (arg3 == 0) return 0;
    if (fd->is_console) {
        if (arg1 == 0) return -1;                             // stdin not writable
        extern void console_window_write(window_t*, const char*, uint32_t);
        char kbuf[256];
        uint32_t done = 0;
        while (done < arg3) {
            uint32_t chunk = arg3 - done;
            if (chunk > sizeof(kbuf)) chunk = sizeof(kbuf);
            if (!copy_from_user(kbuf, (const void*)(arg2 + done), chunk)) break;
            for (uint32_t k = 0; k < chunk; k++) serial_write_char(kbuf[k]);
            // Mirror to the process's console window when one is attached
            // (e.g. ELF launched from the file explorer).
            if (cur->console_win)
                console_window_write((window_t*)cur->console_win, kbuf, chunk);
            done += chunk;
        }
        return done;
    }
    if (fd->is_pipe) {
        if (!fd->pipe_write) return -1;                       // -EBADF
        if (fd->node_handle >= MAX_PIPES) return -1;
        kpipe_t* p = &pipes[fd->node_handle];
        if (!p->in_use) return -1;
        if (!p->r_ends) {
            sig_send(cur->pid, SIGPIPE);
            return -32;                                       // -EPIPE
        }
        uint32_t space = pipe_space(p);
        if (!space) return -11;                               // -EAGAIN
        char kbuf[256];
        uint32_t done = 0;
        while (done < arg3 && pipe_space(p)) {
            uint32_t chunk = arg3 - done;
            if (chunk > sizeof(kbuf)) chunk = sizeof(kbuf);
            if (chunk > pipe_space(p)) chunk = pipe_space(p);
            if (!copy_from_user(kbuf, (const void*)(arg2 + done), chunk)) break;
            for (uint32_t k = 0; k < chunk; k++) {
                p->buf[p->head % PIPE_BUFSZ] = (uint8_t)kbuf[k];
                p->head++;
            }
            done += chunk;
        }
        return done;
    }
    // /dev/null swallows writes successfully.
    {
        fs_node_t* wn = user_fs_node_from_handle(fd->node_handle);
        if (wn && wn == fs_get_devnull()) return arg3;
    }
    if (fd->accmode == 0) return -9;                          // O_RDONLY -EBADF
    fs_node_t* file = user_fs_node_from_handle(fd->node_handle);
    if (!file || file->type != FS_FILE) return -1;
    if (!user_fs_can_write(cur, file)) return -1;
    if (!fs_check_permission(file, FS_PERM_WRITE)) return -1;
    uint32_t offset = fd->append ? file->size : fd->offset;
    uint32_t len = arg3;
    if (offset + len < offset || offset + len > 16 * 1024 * 1024) return -1;
    if (fs_ensure_capacity(file, offset + len) != 0) return -1;
    // A seek past EOF leaves a hole - zero it so stale PMM page
    // contents never leak into reads of the gap.
    if (offset > file->size)
        memset(file->data + file->size, 0, offset - file->size);
    if (!copy_from_user(file->data + offset, (const void*)arg2, len)) return -1;
    if (offset + len > file->size) file->size = offset + len;
    fd->offset = offset + len;
    fs_mark_dirty(file);
    fs_sync();
    return len;
}

int32_t sysimp_lseek(process_t* cur, uint32_t arg1, int32_t arg2, uint32_t arg3) {
    // arg1 = fd, arg2 = signed offset, arg3 = whence (0 SET/1 CUR/2 END)
    if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) return -1;
    proc_fd_t* fd = &cur->fd_table[arg1];
    if (!fd->in_use || fd->is_console) return -1;
    // Pipe descriptors reuse node_handle for the pipe id, which can alias a
    // valid fs handle (index 0, low generation). Seeking a pipe is ESPIPE -
    // never let it resolve through the filesystem handle table.
    if (fd->is_pipe) return -29;
    fs_node_t* file = user_fs_node_from_handle(fd->node_handle);
    if (!file) return -1;
    int64_t base;
    if (arg3 == 0) base = 0;
    else if (arg3 == 1) base = (int64_t)fd->offset;
    else if (arg3 == 2) base = (int64_t)file->size;
    else return -1;
    int64_t no = base + arg2;
    if (no < 0) return -1;
    // The syscall return value is a signed int32, so offsets at or above
    // 2GB cannot be represented without looking like an error.
    if (no > (int64_t)INT32_MAX) return -1;
    fd->offset = (uint32_t)no;
    return (int32_t)no;
}

int32_t sysimp_open(process_t* cur, const char* path, uint32_t arg2) {
    // path = resolved kernel string, arg2 = open flags.
    // Resolves relative to proc cwd; write-intent opens must land
    // under /APPDATA (the ring-3 sandbox).
    #define O_WRONLY 1
    #define O_RDWR   2
    #define O_CREAT  0x40
    #define O_EXCL   0x80
    #define O_TRUNC  0x200
    #define O_APPEND 0x400
    if (!cur || !cur->is_user) return -1;
    fs_node_t* node = resolve_user_path(cur, path);
    uint32_t accmode = arg2 & 3;
    uint32_t want_write = accmode || (arg2 & (O_CREAT | O_TRUNC | O_APPEND));
    if (!node && (arg2 & O_CREAT)) {
        // Create under the resolved parent - sandboxed.
        char leaf[FS_MAX_NAME];
        fs_node_t* parent = resolve_user_parent(cur, path, leaf, sizeof(leaf));
        fs_node_t* appdata = fs_get_appdata();
        if (!parent || !user_fs_can_write(cur, parent)) return -1;
        node = fs_create_file(parent, leaf, 0);
        if (!node) return -1;
        fs_sync();
    } else if (!node) {
        return -2;  // -ENOENT
    } else if (arg2 & O_EXCL && arg2 & O_CREAT) {
        return -17; // -EEXIST
    }
    // Directories are openable read-only so getdents() can enumerate.
    if (node->type != FS_FILE) {
        if (node->type != FS_DIRECTORY || want_write) return -21;   // -EISDIR
    } else if (want_write) {
        fs_node_t* appdata = fs_get_appdata();
        if (node != fs_get_devnull() &&
            !user_fs_can_write(cur, node)) return -1;
        if (!fs_check_permission(node, FS_PERM_WRITE)) return -1;
    } else {
        if (!fs_check_permission(node, FS_PERM_READ)) return -1;
    }
    int fdno = proc_fd_alloc(cur);
    if (fdno < 0) return -24;                                  // -EMFILE
    if (arg2 & O_TRUNC && accmode != 0) {
        node->size = 0;
        fs_mark_dirty(node);
        fs_sync();
    }
    proc_fd_t* fde = &cur->fd_table[fdno];
    memset(fde, 0, sizeof(*fde));
    fde->in_use = 1;
    fde->accmode = (uint8_t)accmode;
    fde->append = (arg2 & O_APPEND) ? 1 : 0;
    fde->node_handle = fs_node_handle(node);
    fde->offset = fde->append ? node->size : 0;
    return fdno;
}

int32_t sysimp_sbrk(process_t* cur, int32_t incr) {
    // incr = signed increment for the program break. Returns the old
    // break. Grows by mapping pages; shrink is logical-only (pages
    // stay mapped - malloc can grow back into them).
    if (!cur || !cur->is_user) return -1;
    uint32_t old = cur->heap_next_va;
    if (incr == 0) return (int32_t)old;
    int64_t nb = (int64_t)old + incr;
    if (nb < 0x40000000 || nb > 0x42000000) return -1;
    if (incr > 0) {
        // Map only the pages BEYOND the last already-mapped page:
        // heap_next_va is byte-exact, so its page may be live heap -
        // remapping it would leak the phys page and zero app data.
        uint32_t map_from = (old + 4095u) & ~4095u;
        uint32_t map_to   = ((uint32_t)nb + 4095u) & ~4095u;
        uint32_t* pd = (uint32_t*)process_get_page_directory();
        uint32_t va;
        for (va = map_from; va < map_to; va += 4096) {
            uint32_t phys = (uint32_t)pmm_alloc_page();
            if (!phys) break;
            if (map_page_for_directory(pd, va, phys, PAGE_RW | PAGE_USER) < 0) {
                pmm_free_page((void*)phys);
                break;
            }
            memset((void*)va, 0, 4096);
        }
        if (va < map_to) {
            paging_unmap_user_range(pd, map_from, va);
            return -1;
        }
    } else {
        uint32_t from = ((uint32_t)nb + 4095u) & ~4095u;
        uint32_t to = (old + 4095u) & ~4095u;
        paging_unmap_user_range((uint32_t*)process_get_page_directory(), from, to);
    }
    cur->heap_next_va = (uint32_t)nb;
    return (int32_t)old;
}

// ---------------------------------------------------------------------------

// Returns the stack pointer the interrupt epilogue should resume on: the
// incoming frame for normal syscalls, or another process's saved frame after
// a context switch (yield/sleep/exit).
// Files executable in the exec sense (.ELF binaries) report permission
// 0777; other files 0666. bash's command search tests execute bits.
static uint32_t stat_mode_for(fs_node_t* n) {
    uint32_t base = (n->type == FS_DIRECTORY) ? 0x4000 : 0x8000;
    if (n->type != FS_DIRECTORY) {
        const char* nm = n->name;
        int l = 0;
        while (nm[l]) l++;
        if (l >= 4 && nm[l-4] == '.' && nm[l-3] == 'E' && nm[l-2] == 'L' && nm[l-1] == 'F')
            return base | 0777;
    }
    return base | 0666;
}

static uint32_t syscall_capability_word(uint32_t index) {
    if (index == 0) {
        uint32_t caps = GK_CAP_GUI_CORE | GK_CAP_GUI_BLIT |
            GK_CAP_GUI_READBACK | GK_CAP_GUI_WINDOW_STATE |
            GK_CAP_FILE_IO | GK_CAP_FILE_METADATA | GK_CAP_FILE_TRUNCATE |
            GK_CAP_PROCESS_SPAWN | GK_CAP_PROCESS_THREADS |
            GK_CAP_PROCESS_LIST | GK_CAP_SHELL_PIPES |
            GK_CAP_RTC | GK_CAP_INPUT_MOUSE_EXTENDED | GK_CAP_AUDIO_BEEP;
#ifdef NETWORK_ENABLED
        caps |= GK_CAP_PRIVATE_STORAGE | GK_CAP_NET_TCP_CLIENT |
            GK_CAP_NET_TCP_SERVER | GK_CAP_NET_UDP | GK_CAP_NET_TLS |
            GK_CAP_DEBUG;
#endif
        return caps;
    }
    if (index == 1) return 0;
    return (uint32_t)-GK_ERR_INVAL;
}

uint32_t syscall_dispatcher(registers_t* regs) {
    // Linux guests share int 0x80 but use the Linux i386 syscall ABI.
    // linux_dispatch() either handles the call (returns nonzero esp) or
    // rewrites regs to the equivalent Gemini syscall and returns 0 so the
    // regular switch below handles it - the ABI and errno conventions are
    // identical.
    {
        process_t* _lc = process_get_current();
        if (_lc && _lc->is_linux) {
            extern uint32_t linux_dispatch(registers_t*);
            uint32_t esp = linux_dispatch(regs);
            if (esp) return esp;
        }
    }

    uint32_t num = regs->eax;
    uint32_t arg1 = regs->ebx;
    uint32_t arg2 = regs->ecx;
    uint32_t arg3 = regs->edx;
    uint32_t arg4 = regs->esi; // Standard x86 calling convention: EAX=num, EBX,ECX,EDX,ESI=args

    uint32_t ret = 0;

    switch (num) {
        case SYS_GET_TICKS:
            ret = timer_ticks;
            break;
        case SYS_ABI_VERSION:
            ret = GEMINI_ABI_VERSION;
            break;
        case SYS_CAPABILITIES:
            ret = syscall_capability_word(arg1);
            break;
        case SYS_PMM_ALLOC:
            // Kernel-only: an unguarded raw-PMM alloc is a ring-3 DoS vector
            // (pages can be leaked forever). Apps use SYS_MEM_ALLOC instead.
            if (process_get_page_directory() != (uint32_t)paging_get_kernel_directory()) { ret = (uint32_t)-1; break; }
            ret = (uint32_t)pmm_alloc_page();
            break;
        case SYS_PMM_FREE:
            // Only allow freeing physical pages from kernel (trusted) context
            if (process_get_page_directory() != (uint32_t)paging_get_kernel_directory()) { ret = (uint32_t)-1; break; }
            pmm_free_pages((void*)arg1, 1);
            break;
        case SYS_GUI_FILL_RECT: {
            window_t* w = gui_validate_window((void*)arg1);
            if (!w || !syscall_window_owned(regs, w)) { ret = (uint32_t)-1; break; }
            win_fill_rect(w, arg2, arg3, (uint16_t)(arg4 >> 16), (uint16_t)(arg4 & 0xFFFF), regs->edi);
            break;
        }
        case SYS_GUI_DRAW_STRING: {
            window_t* w = gui_validate_window((void*)arg1);
            if (!w || !syscall_window_owned(regs, w)) { ret = (uint32_t)-1; break; }
            {
                char tmpstr[256];
                if (copy_string_from_user(tmpstr, (const char*)arg4, sizeof(tmpstr)) < 0) { ret = (uint32_t)-1; break; }
                win_draw_string(w, arg2, arg3, tmpstr, regs->edi);
            }
            break;
        }
        case SYS_GUI_SET_PIXEL: {
            window_t* w = gui_validate_window((void*)arg1);
            if (!w || !syscall_window_owned(regs, w)) { ret = (uint32_t)-1; break; }
            win_set_pixel(w, arg2, arg3, regs->edi);
            break;
        }
        case SYS_GUI_BLIT: {
            // Bulk blit: (win, x, y, w<<16|h, src_argb*) - one syscall for a
            // whole rectangle instead of a SET_PIXEL per pixel.
            window_t* w = gui_validate_window((void*)arg1);
            if (!w || !syscall_window_owned(regs, w)) { ret = (uint32_t)-1; break; }
            uint32_t bw = (uint16_t)(arg4 >> 16), bh = (uint16_t)(arg4 & 0xFFFF);
            uint64_t need = (uint64_t)bw * bh * 4;
            if (!bw || !bh || need > (uint64_t)GK_GUI_MAX_BLIT_PIXELS * 4u ||
                !user_mem_check((const void*)regs->edi, (uint32_t)need)) {
                ret = (uint32_t)-14; break;
            }
            win_blit_pixels(w, (int32_t)arg2, (int32_t)arg3, bw, bh,
                            (const uint32_t*)regs->edi);
            ret = 0;
            break;
        }
        case SYS_GUI_READ: {
            // Bulk readback: (win, x, y, w<<16|h, dst_argb*) - inverse of BLIT.
            window_t* w = gui_validate_window((void*)arg1);
            if (!w || !syscall_window_owned(regs, w)) { ret = (uint32_t)-1; break; }
            uint32_t bw = (uint16_t)(arg4 >> 16), bh = (uint16_t)(arg4 & 0xFFFF);
            uint64_t need = (uint64_t)bw * bh * 4;
            if (!bw || !bh || need > (uint64_t)GK_GUI_MAX_BLIT_PIXELS * 4u ||
                !user_mem_check_write((const void*)regs->edi, (uint32_t)need)) {
                ret = (uint32_t)-14; break;
            }
            win_read_pixels(w, (int32_t)arg2, (int32_t)arg3, bw, bh,
                            (uint32_t*)regs->edi);
            ret = 0;
            break;
        }
        case SYS_GUI_WIN_CREATE: {
            uint32_t x = arg1; uint32_t y = arg2;
            uint32_t w = (uint16_t)(arg3 >> 16); uint32_t h = (uint16_t)(arg3 & 0xFFFF);
            {
                char title[128];
                if (copy_string_from_user(title, (const char*)arg4, sizeof(title)) < 0) { ret = 0; break; }
                window_t* nw = create_window(x, y, w, h, title);
            // Stamp window ownership so it is destroyed when the process exits
            if (nw && (regs->cs & 3) == 3) {
                process_t* creator = process_get_current();
                if (creator) nw->owner_pid = creator->pid;
            }
            // Ring-3 callers get an opaque slot+generation handle; a raw
            // window_t* would silently rebind whenever the window array
            // reorders.
            ret = nw ? gui_window_handle(nw) : 0;
            }
            break;
        }
        case SYS_GUI_SET_TITLE: {
            window_t* w = gui_validate_window((void*)arg1);
            if (!w || !syscall_window_owned(regs, w)) { ret = (uint32_t)-1; break; }
            {
                char title[32];
                if (copy_string_from_user(title, (const char*)arg2, sizeof(title)) < 0) { ret = (uint32_t)-1; break; }
                int i;
                for (i = 0; i < 31 && title[i]; i++) w->title[i] = title[i];
                w->title[i] = '\0';
                gui_request_window_redraw(w);
            }
            ret = 0;
            break;
        }
        case SYS_GUI_WIN_STATE: {
            window_t* w = gui_validate_window((void*)arg1);
            if (!w || !syscall_window_owned(regs, w)) { ret = (uint32_t)-1; break; }
            gui_request_damage(w->x, w->y, w->width, w->height);
            switch (arg2) {
            case 0:                                   // minimize
                w->visible = 0; w->minimized = 1; w->focused = 0;
                gui_refocus_topmost(w);
                break;
            case 1:                                   // maximize
                if (!w->maximized) {
                    w->old_x = w->x; w->old_y = w->y;
                    w->old_width = w->width; w->old_height = w->height;
                    w->x = 0; w->y = 0;
                    w->width = get_screen_width();
                    w->height = get_screen_height() - 68;
                    w->maximized = 1;
                    reallocate_window_buffer(w, w->width, w->height);
                }
                w->visible = 1; w->minimized = 0;
                break;
            case 2:                                   // restore / show
                if (w->maximized) {
                    w->x = w->old_x; w->y = w->old_y;
                    w->width = w->old_width; w->height = w->old_height;
                    w->maximized = 0;
                    reallocate_window_buffer(w, w->width, w->height);
                }
                w->visible = 1; w->minimized = 0;
                break;
            case 3: {                                 // set geometry
                uint32_t nx = (int16_t)(arg3 & 0xFFFF);
                uint32_t ny = (int16_t)(arg3 >> 16);
                uint32_t nw = (uint16_t)(arg4 >> 16);
                uint32_t nh = (uint16_t)(arg4 & 0xFFFF);
                w->x = nx; w->y = ny;
                if (nw && nh && (nw != w->width || nh != w->height)) {
                    w->width = nw; w->height = nh;
                    reallocate_window_buffer(w, nw, nh);
                }
                w->visible = 1; w->minimized = 0; w->maximized = 0;
                break;
            }
            case 4:                                   // hide
                w->visible = 0; w->focused = 0;
                gui_refocus_topmost(w);
                break;
            }
            if (w->visible) gui_request_window_redraw(w);
            gui_request_damage(w->x, w->y, w->width, w->height);
            gui_request_taskbar_redraw();
            ret = 0;
            break;
        }
        case SYS_FS_CREATE:
            // arg1 = parent dir handle, arg2 = name, arg3 = size
            // Ring-3 callers may only create inside /APPDATA.
            {
                fs_node_t* parent = user_fs_node_from_handle(arg1);
                if (!parent || parent->type != FS_DIRECTORY) { ret = 0; break; }
                fs_node_t* appdata = fs_get_appdata();
                if ((regs->cs & 3) == 3 && !user_fs_can_write(process_get_current(), parent)) { ret = 0; break; }
                char fname[128];
                if (copy_string_from_user(fname, (const char*)arg2, sizeof(fname)) < 0) { ret = 0; break; }
                {
                    fs_node_t* created = fs_create_file(parent, fname, arg3);
                    if (created) fs_sync();
                    ret = (uint32_t)fs_node_handle(created);
                }
            }
            break;
        case SYS_FS_OPEN: {
            // arg1 = user path, arg2 = flags (bit0: create if missing), arg3 = create size
            char path[96];
            if (copy_string_from_user(path, (const char*)arg1, sizeof(path)) < 0) { ret = 0; break; }
            fs_node_t* node = fs_resolve_path(path);
            if (node && !user_fs_access(process_get_current(), node)) { ret = 0; break; }
            if (!node && (arg2 & 1)) {
                // Materialize /APPDATA before resolving so an app can always
                // create its own data dir contents.
                fs_node_t* appdata = fs_get_appdata();
                char leaf[FS_MAX_NAME];
                fs_node_t* parent = fs_resolve_parent(path, leaf, sizeof(leaf));
                // Ring-3 callers may only create inside /APPDATA.
                if (parent && (regs->cs & 3) == 3 && !fs_node_under(parent, appdata)) parent = 0;
                if (parent) node = fs_create_file(parent, leaf, arg3 ? arg3 : 4096);
                if (node) {
                    // arg3 is buffer capacity - a new file starts logically
                    // empty (size 0) so reads see EOF, not zero-padding.
                    node->size = 0;
                    fs_sync();
                }
            }
            ret = (uint32_t)fs_node_handle(node);
            break;
        }
        case SYS_FS_READ: {
            // arg1 = fs_node handle, arg2 = user buffer, arg3 = len, arg4 = offset
            fs_node_t* file = user_fs_node_from_handle(arg1);
            if (!file || file->type != FS_FILE || !file->data) { ret = 0; break; }
            if (!fs_check_permission(file, FS_PERM_READ)) { ret = 0; break; }
            uint32_t offset = arg4;
            if (offset >= file->size) { ret = 0; break; }
            uint32_t to_read = arg3;
            // Compare against size-offset to avoid a wrap when arg3 is huge.
            if (to_read > file->size - offset) to_read = file->size - offset;
            if (to_read == 0) { ret = 0; break; }
            if (!copy_to_user((void*)arg2, file->data + offset, to_read)) { ret = 0; break; }
            ret = to_read;
            break;
        }
        case SYS_FS_LIST: {
            // arg1 = fs_node handle, arg2 = user buffer (char*), arg3 = buffer size
            fs_node_t* dir = user_fs_node_from_handle(arg1);
            if (!dir || dir->type != FS_DIRECTORY) { ret = 0; break; }
            if (!fs_check_permission(dir, FS_PERM_READ)) { ret = 0; break; }
            char* user_buf = (char*)arg2;
            uint32_t buf_size = arg3;
            if (buf_size == 0 || buf_size > 0xFFFFFFFFu - arg2) { ret = 0; break; }
            fs_node_t* children[FS_MAX_CHILDREN];
            int count = fs_list_dir(dir, children, FS_MAX_CHILDREN);
            uint32_t written = 0;
            for (int i = 0; i < count; i++) {
                if (!user_fs_access(process_get_current(), children[i])) continue;
                const char* name = children[i]->name;
                uint32_t name_len = (uint32_t)util_strlen(name);
                if (written + name_len + 1 > buf_size) break;
                if (!copy_to_user(user_buf + written, name, name_len)) { ret = 0; break; }
                written += name_len;
                if (written < buf_size) {
                    if (!copy_to_user(user_buf + written, "\n", 1)) { ret = 0; break; }
                    written += 1;
                }
            }
            // Null-terminate if space
            if (written < buf_size) {
                copy_to_user(user_buf + written, "\0", 1);
            } else if (buf_size > 0) {
                // ensure last byte is NUL if possible
                copy_to_user(user_buf + buf_size - 1, "\0", 1);
            }
            ret = written;
            break;
        }
        case SYS_PROCESS_YIELD:
            regs->eax = ret;
            return syscall_process_yield(regs);
        case SYS_PROCESS_SLEEP:
            regs->eax = ret;
            return syscall_process_sleep(regs);
        case SYS_PROCESS_EXIT:
            regs->eax = ret;
            return syscall_process_exit(regs);
        case SYS_PROCESS_CREATE:
            // Only kernel (trusted) context may create new processes via this syscall
            if (process_get_page_directory() != (uint32_t)paging_get_kernel_directory()) { ret = 0; break; }
            {
                char pname[64];
                if (copy_string_from_user(pname, (const char*)arg1, sizeof(pname)) < 0) { ret = 0; break; }
                ret = process_create(pname, (void(*)(void))arg2, arg3);
            }
            break;
        case SYS_PROCESS_CREATE_USER:
            // Only kernel (trusted) context may create user processes via this syscall
            if (process_get_page_directory() != (uint32_t)paging_get_kernel_directory()) { ret = 0; break; }
            {
                char pname[64];
                if (copy_string_from_user(pname, (const char*)arg1, sizeof(pname)) < 0) { ret = 0; break; }
                // arg2 = pointer to binary data, arg3 = binary size, arg4 = priority
                ret = process_create_user(pname, (void*)arg2, arg3, arg4);
            }
            break;
        case SYS_MEM_ALLOC: {
            // Ring-3 only: grow the process's user heap by mapping fresh pages.
            if ((regs->cs & 3) != 3) { ret = 0; break; }
            process_t* cur = process_get_current();
            if (!cur || !cur->heap_next_va || arg1 == 0) { ret = 0; break; }
            uint32_t bytes = (arg1 + 4095) & ~4095u;
            if (bytes == 0) { ret = 0; break; }   // arg1 wrapped around 4GB
            // heap_next_va is byte-exact (SYS_SBRK) - round the base UP so
            // we never remap the live page containing the current break.
            uint32_t base = (cur->heap_next_va + 4095u) & ~4095u;
            // Cap the user heap region at 32MB (0x40000000-0x42000000).
            // Compare as a difference - base + bytes wraps for huge arg1.
            if (base >= 0x42000000 || bytes > 0x42000000 - base) { ret = 0; break; }
            uint32_t* pd = (uint32_t*)process_get_page_directory();
            uint32_t mapped = 0;
            for (uint32_t off = 0; off < bytes; off += 4096) {
                uint32_t phys = (uint32_t)pmm_alloc_page();
                if (!phys) {
                    // Roll back the pages we just mapped - leaving them live
                    // but unreachable leaks both the VA range and the frames.
                    paging_unmap_user_range(pd, base, base + mapped);
                    ret = 0; base = 0; break;
                }
                if (map_page_for_directory(pd, base + off, phys, PAGE_RW | PAGE_USER) < 0) {
                    pmm_free_page((void*)phys);
                    paging_unmap_user_range(pd, base, base + mapped);
                    ret = 0; base = 0; break;
                }
                memset((void*)(base + off), 0, 4096);  // runs under caller's pd
                mapped += 4096;
            }
            if (base) {
                cur->heap_next_va = base + bytes;
                ret = base;
            }
            break;
        }
        case SYS_FS_WRITE: {
            // arg1 = node handle, arg2 = user buffer, arg3 = len, arg4 = offset
            // Ring-3 callers may only write inside /APPDATA.
            fs_node_t* file = user_fs_node_from_handle(arg1);
            if (!file || file->type != FS_FILE) { ret = 0; break; }
            if ((regs->cs & 3) == 3 && !user_fs_can_write(process_get_current(), file)) { ret = 0; break; }
            if (!fs_check_permission(file, FS_PERM_WRITE)) { ret = 0; break; }
            uint32_t offset = arg4, len = arg3;
            if (len == 0) { ret = 0; break; }
            // offset+len must not wrap and must stay under the file-size cap
            // (fs_ensure_capacity would see the wrapped value and undersize the
            // allocation, then the copy would write far out of bounds).
            if (offset + len < offset || offset + len > 16 * 1024 * 1024) { ret = 0; break; }
            if (fs_ensure_capacity(file, offset + len) != 0) { ret = 0; break; }
            if (!copy_from_user(file->data + offset, (const void*)arg2, len)) { ret = 0; break; }
            if (offset + len > file->size) file->size = offset + len;
            fs_mark_dirty(file);
            fs_sync();
            ret = len;
            break;
        }
        case SYS_FS_SIZE: {
            // arg1 = node handle -> file size in bytes
            fs_node_t* file = user_fs_node_from_handle(arg1);
            ret = (file && file->type == FS_FILE) ? file->size : (uint32_t)-1;
            break;
        }
        case SYS_FS_DELETE: {
            // arg1 = node handle (file or empty dir)
            // Ring-3 callers may only delete inside /APPDATA.
            fs_node_t* node = user_fs_node_from_handle(arg1);
            if (!node) { ret = (uint32_t)-1; break; }
            fs_node_t* appdata = fs_get_appdata();
            if ((regs->cs & 3) == 3 &&
                (user_fs_protected_root(node) || !user_fs_can_write(process_get_current(), node))) { ret = (uint32_t)-1; break; }
            if (!fs_check_permission(node, FS_PERM_WRITE)) { ret = (uint32_t)-1; break; }
            ret = (fs_delete_permanent(node) == 0) ? 0 : (uint32_t)-1;
            fs_sync();
            break;
        }
        case SYS_SPEAKER_BEEP:
            // arg1 = frequency in Hz; 0 silences the speaker. Non-blocking:
            // the caller composes duration with SYS_PROCESS_SLEEP. Any
            // ring-3 process may drive the speaker; it is stopped when the
            // owner process exits (process_release_resources).
            if (arg1) speaker_beep(arg1); else speaker_stop();
            ret = 0;
            break;
        case SYS_INPUT_POLL: {
            // arg1 = window handle, arg2 = user app_event_t*
            window_t* w = gui_validate_window((void*)arg1);
            if (!w || !syscall_window_owned(regs, w)) { ret = (uint32_t)-1; break; }
            app_event_t ev;
            if (!gui_pop_event(w, &ev)) { ret = 0; break; }
            if (!copy_to_user((void*)arg2, &ev, sizeof(ev))) { ret = (uint32_t)-1; break; }
            ret = 1;
            break;
        }
        case SYS_SBRK:
            ret = (uint32_t)sysimp_sbrk(process_get_current(), (int32_t)arg1);
            break;
        case SYS_GETPID: {
            process_t* cur = process_get_current();
            ret = cur ? cur->pid : 0;
            break;
        }
        case SYS_WRITE:
            ret = (uint32_t)sysimp_write(process_get_current(), arg1, arg2, arg3);
            break;
        case SYS_READ:
            ret = (uint32_t)sysimp_read(process_get_current(), arg1, arg2, arg3);
            break;
        case SYS_OPEN: {
            // arg1 = user path string, arg2 = open flags.
            process_t* cur = process_get_current();
            char path[128];
            if (fetch_user_path(path, (const char*)arg1, sizeof(path)) < 0) {
                ret = (uint32_t)-1; break;
            }
            ret = (uint32_t)sysimp_open(cur, path, arg2);
            break;
        }
        case SYS_CLOSE: {
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use) { ret = (uint32_t)-1; break; }
            posix_fd_release(fd);
            ret = 0;
            break;
        }
        case SYS_LSEEK:
            ret = (uint32_t)sysimp_lseek(process_get_current(), arg1, (int32_t)arg2, arg3);
            break;
        case SYS_ISATTY: {
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = 0; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            ret = (fd->in_use && fd->is_console) ? 1 : 0;
            break;
        }
        case SYS_PIPE: {
            // arg1 = user int[2] - allocates an anonymous pipe: fds[0] read,
            // fds[1] write.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            int pi = -1;
            for (int i = 0; i < MAX_PIPES; i++)
                if (!pipes[i].in_use) { pi = i; break; }
            int fr, fw;
            if (pi < 0) { ret = (uint32_t)-24; break; }
            fr = proc_fd_alloc(cur);
            if (fr < 0) { ret = (uint32_t)-24; break; }
            cur->fd_table[fr].in_use = 1;   // mark BEFORE allocating fw
            fw = proc_fd_alloc(cur);
            if (fw < 0) { cur->fd_table[fr].in_use = 0; ret = (uint32_t)-24; break; }
            kpipe_t* p = &pipes[pi];
            memset(p, 0, sizeof(*p));
            p->in_use = 1; p->r_ends = 1; p->w_ends = 1;
            cur->fd_table[fr].in_use = 1;
            cur->fd_table[fr].is_pipe = 1;
            cur->fd_table[fr].pipe_write = 0;
            cur->fd_table[fr].node_handle = (uint32_t)pi;
            cur->fd_table[fw].in_use = 1;
            cur->fd_table[fw].is_pipe = 1;
            cur->fd_table[fw].pipe_write = 1;
            cur->fd_table[fw].node_handle = (uint32_t)pi;
            uint32_t out[2] = { (uint32_t)fr, (uint32_t)fw };
            ret = copy_to_user((void*)arg1, out, sizeof(out)) ? 0 : (uint32_t)-1;
            if ((int)ret < 0) {   // copy failed - roll back
                posix_fd_release(&cur->fd_table[fr]);
                posix_fd_release(&cur->fd_table[fw]);
            }
            break;
        }
        case SYS_FTRUNCATE: {
            // arg1 = fd, arg2 = new length. Shrink drops tail bytes; growth
            // zero-fills within allocated capacity.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use || fd->is_console || fd->is_pipe) { ret = (uint32_t)-9; break; }
            fs_node_t* n = user_fs_node_from_handle(fd->node_handle);
            if (!n || n->type != FS_FILE) { ret = (uint32_t)-1; break; }
            if (fd->accmode == 0) { ret = (uint32_t)-9; break; }  // O_RDONLY -EBADF
            if ((int32_t)arg2 < 0) { ret = (uint32_t)-22; break; }
            fs_node_t* appdata = fs_get_appdata();
            if (!user_fs_can_write(process_get_current(), n)) { ret = (uint32_t)-1; break; }
            // Growth must extend the allocation, not stop at whatever
            // capacity the file happens to have - otherwise truncate-to-grow
            // fails on almost every file (a fresh file has zero capacity).
            if (arg2 > n->allocated_size &&
                fs_ensure_capacity(n, arg2) != 0) { ret = (uint32_t)-27; break; } // -EFBIG
            if (arg2 > n->size && n->data)
                memset(n->data + n->size, 0, arg2 - n->size);
            n->size = arg2;
            fs_mark_dirty(n);
            fs_sync();
            ret = 0;
            break;
        }
        case SYS_TRUNCATE: {
            // arg1 = user path, arg2 = new length.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            char path[128];
            if (fetch_user_path(path, (const char*)arg1, sizeof(path)) < 0) {
                ret = (uint32_t)-1; break;
            }
            fs_node_t* n = resolve_user_path(cur, path);
            if (!n) { ret = (uint32_t)-2; break; }               // -ENOENT
            if (n->type != FS_FILE) { ret = (uint32_t)-21; break; } // -EISDIR
            if ((int32_t)arg2 < 0) { ret = (uint32_t)-22; break; }
            fs_node_t* appdata = fs_get_appdata();
            if (!user_fs_can_write(process_get_current(), n)) { ret = (uint32_t)-1; break; }
            // Growth must extend the allocation, not stop at whatever
            // capacity the file happens to have - otherwise truncate-to-grow
            // fails on almost every file (a fresh file has zero capacity).
            if (arg2 > n->allocated_size &&
                fs_ensure_capacity(n, arg2) != 0) { ret = (uint32_t)-27; break; } // -EFBIG
            if (arg2 > n->size && n->data)
                memset(n->data + n->size, 0, arg2 - n->size);
            n->size = arg2;
            fs_mark_dirty(n);
            fs_sync();
            ret = 0;
            break;
        }
        case SYS_DUP2: {
            // arg1 = oldfd, arg2 = newfd (0xFFFFFFFF = dup: lowest free)
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* old = &cur->fd_table[arg1];
            if (!old->in_use) { ret = (uint32_t)-9; break; }  // -EBADF
            uint32_t nfd = arg2;
            if (nfd == 0xFFFFFFFF) {
                nfd = PROC_MAX_FDS;
                for (uint32_t i = 0; i < PROC_MAX_FDS; i++)
                    if (!cur->fd_table[i].in_use) { nfd = i; break; }
                if (nfd == PROC_MAX_FDS) { ret = (uint32_t)-24; break; }
            } else if (nfd >= PROC_MAX_FDS) { ret = (uint32_t)-9; break; }
            if (nfd == arg1) { ret = nfd; break; }
            if (cur->fd_table[nfd].in_use) posix_fd_release(&cur->fd_table[nfd]);
            uint8_t was_pipe = old->is_pipe, was_pw = old->pipe_write;
            uint32_t ph = old->node_handle;
            cur->fd_table[nfd] = *old;
            if (was_pipe && ph < MAX_PIPES) {
                if (was_pw) pipes[ph].w_ends++; else pipes[ph].r_ends++;
            }
            ret = nfd;
            break;
        }
        case SYS_GETDENTS: {
            // arg1 = fd (must be an open directory), arg2 = user buf,
            // arg3 = count. Emits packed dirent records:
            //   u32 d_ino | u16 d_reclen | u8 d_type | char d_name[]
            // fd->offset tracks the next child index.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use || fd->is_console || fd->is_pipe) { ret = (uint32_t)-1; break; }
            fs_node_t* dir = user_fs_node_from_handle(fd->node_handle);
            if (!dir || dir->type != FS_DIRECTORY) { ret = (uint32_t)-20; break; } // -ENOTDIR
            uint32_t written = 0;
            uint32_t i = fd->offset;
            while (i < (uint32_t)dir->child_count) {
                fs_node_t* c = fs_get_node(dir->children[i]);
                i++;
                if (!c || !c->in_use || !user_fs_access(cur, c)) continue;
                uint32_t nl = util_strlen(c->name);
                uint32_t reclen = (4 + 2 + 1 + nl + 1 + 3) & ~3u;
                if (written + reclen > arg3) { i--; break; }
                // Max record: 4+2+1+63+1 = 71 -> 72 aligned. rec must cover it.
                uint8_t rec[80];
                memset(rec, 0, reclen > sizeof(rec) ? sizeof(rec) : reclen);
                *(uint32_t*)rec = (uint32_t)fs_get_index(c);
                *(uint16_t*)(rec + 4) = (uint16_t)reclen;
                rec[6] = (c->type == FS_DIRECTORY) ? 4 : 8;   // DT_DIR / DT_REG
                memcpy(rec + 7, c->name, nl + 1);
                if (!copy_to_user((void*)(arg2 + written), rec, reclen)) break;
                written += reclen;
            }
            fd->offset = i;
            ret = written;
            break;
        }
        case SYS_FSTAT: {
            // arg1 = fd, arg2 = user struct kstat* {mode,size,ino}
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use) { ret = (uint32_t)-1; break; }
            uint32_t kstat[3];
            if (fd->is_console) {
                kstat[0] = 0x2000 | 0666;   // S_IFCHR | rw
                kstat[1] = 0;
                kstat[2] = 0;
            } else {
                fs_node_t* n = user_fs_node_from_handle(fd->node_handle);
                if (!n) { ret = (uint32_t)-1; break; }
                kstat[0] = stat_mode_for(n);
                kstat[1] = n->size;
                kstat[2] = (uint32_t)fs_get_index(n);
            }
            ret = copy_to_user((void*)arg2, kstat, sizeof(kstat)) ? 0 : (uint32_t)-1;
            break;
        }
        case SYS_STAT: {
            // arg1 = user path, arg2 = user kstat*
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            char path[128];
            if (fetch_user_path(path, (const char*)arg1, sizeof(path)) < 0) {
                ret = (uint32_t)-1; break;
            }
            fs_node_t* n = resolve_user_path(cur, path);
            if (!n) { ret = (uint32_t)-2; break; }      // -ENOENT
            uint32_t kstat[3] = {
                stat_mode_for(n),
                n->size,
                (uint32_t)fs_get_index(n)
            };
            ret = copy_to_user((void*)arg2, kstat, sizeof(kstat)) ? 0 : (uint32_t)-1;
            break;
        }
        case SYS_UNLINK: {
            // arg1 = user path - files only, and only inside /APPDATA.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            char path[128];
            if (fetch_user_path(path, (const char*)arg1, sizeof(path)) < 0) {
                ret = (uint32_t)-1; break;
            }
            fs_node_t* n = resolve_user_path(cur, path);
            fs_node_t* appdata = fs_get_appdata();
            if (!n || n->type != FS_FILE || user_fs_protected_root(n) || !user_fs_can_write(cur, n)) { ret = (uint32_t)-1; break; }
            // POSIX unlink = permanent removal, not a recycle-bin move.
            ret = fs_delete_permanent(n) == 0 ? 0 : (uint32_t)-1;
            if (ret == 0) fs_sync();
            break;
        }
        case SYS_RMDIR: {
            // arg1 = user path - removes an EMPTY dir under /APPDATA only.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            char path[128];
            if (fetch_user_path(path, (const char*)arg1, sizeof(path)) < 0) {
                ret = (uint32_t)-1; break;
            }
            fs_node_t* n = resolve_user_path(cur, path);
            fs_node_t* appdata = fs_get_appdata();
            if (!n) { ret = (uint32_t)-2; break; }                  // -ENOENT
            if (n->type != FS_DIRECTORY) { ret = (uint32_t)-20; break; } // -ENOTDIR
            if (user_fs_protected_root(n) || !user_fs_can_write(cur, n)) {
                ret = (uint32_t)-1; break;                        // sandbox
            }
            if (n->child_count > 0) { ret = (uint32_t)-39; break; } // -ENOTEMPTY
            ret = fs_delete_permanent(n) == 0 ? 0 : (uint32_t)-1;
            if (ret == 0) fs_sync();
            break;
        }
        case SYS_MKDIR: {
            // arg1 = user path - creates a dir under /APPDATA only.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            char path[128];
            if (fetch_user_path(path, (const char*)arg1, sizeof(path)) < 0) {
                ret = (uint32_t)-1; break;
            }
            if (resolve_user_path(cur, path)) { ret = (uint32_t)-17; break; } // -EEXIST
            char leaf[FS_MAX_NAME];
            fs_node_t* parent = resolve_user_parent(cur, path, leaf, sizeof(leaf));
            fs_node_t* appdata = fs_get_appdata();
            if (!parent || !user_fs_can_write(cur, parent)) {
                ret = (uint32_t)-1; break;
            }
            ret = fs_create_dir(parent, leaf) ? 0 : (uint32_t)-1;
            if (ret == 0) fs_sync();
            break;
        }
        case SYS_RENAME: {
            // arg1 = old path, arg2 = new path - files/dirs under /APPDATA.
            // POSIX semantics: a plain-file destination is replaced; an empty
            // dir destination is replaced; anything else is an error.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            char oldp[128], newp[128];
            if (fetch_user_path(oldp, (const char*)arg1, sizeof(oldp)) < 0 ||
                fetch_user_path(newp, (const char*)arg2, sizeof(newp)) < 0) {
                ret = (uint32_t)-1; break;
            }
            fs_node_t* src = resolve_user_path(cur, oldp);
            fs_node_t* appdata = fs_get_appdata();
            if (!src) { ret = (uint32_t)-2; break; }           // -ENOENT
            if (user_fs_protected_root(src) || !user_fs_can_write(cur, src)) {
                ret = (uint32_t)-1; break;                    // sandbox
            }
            char leaf[FS_MAX_NAME];
            fs_node_t* dparent = resolve_user_parent(cur, newp, leaf, sizeof(leaf));
            if (!dparent || !user_fs_can_write(cur, dparent)) {
                ret = (uint32_t)-1; break;
            }
            fs_node_t* dst = fs_find_child(dparent, leaf);
            if (dst == src) { ret = 0; break; }               // rename to self
            if (dst) {
                if (src->type == FS_DIRECTORY && dst->type != FS_DIRECTORY) {
                    ret = (uint32_t)-20; break;               // -ENOTDIR
                }
                if (src->type != FS_DIRECTORY && dst->type == FS_DIRECTORY) {
                    ret = (uint32_t)-21; break;               // -EISDIR
                }
                if (dst->type == FS_DIRECTORY && dst->child_count > 0) {
                    ret = (uint32_t)-17; break;               // -EEXIST/ENOTEMPTY
                }
                if (fs_delete_permanent(dst) != 0) { ret = (uint32_t)-1; break; }
            }
            fs_node_t* old_parent = fs_get_node(src->parent);
            if (fs_move(src, dparent, leaf) != 0) { ret = (uint32_t)-1; break; }
            fs_mark_dirty(src);
            if (old_parent) fs_mark_dirty(old_parent);
            fs_mark_dirty(dparent);
            fs_sync();
            ret = 0;
            break;
        }
        case SYS_GETCWD: {
            // arg1 = user buf, arg2 = len - writes the cwd's absolute path.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            fs_node_t* n = cur->cwd ? cur->cwd : fs_get_appdata();
            if (!n) n = fs_get_root();
            // Walk up the parent chain collecting component names.
            char parts[12][FS_MAX_NAME];
            int depth = 0;
            while (n && n->parent >= 0 && depth < 12) {
                memcpy(parts[depth], n->name, FS_MAX_NAME);
                parts[depth][FS_MAX_NAME - 1] = 0;
                depth++;
                n = fs_get_node(n->parent);
            }
            char out[256];                 // 12 levels of 63-char names won't
            uint32_t pos = 0;              // fit in 128 - truncate, never overrun
            if (depth == 0) {
                out[pos++] = '/';
            } else {
                for (int i = depth - 1; i >= 0 && pos < sizeof(out) - FS_MAX_NAME - 1; i--) {
                    out[pos++] = '/';
                    for (int j = 0; parts[i][j]; j++) out[pos++] = parts[i][j];
                }
            }
            out[pos] = 0;
            if (pos + 1 > arg2) { ret = (uint32_t)-34; break; }  // -ERANGE
            ret = copy_to_user((void*)arg1, out, pos + 1) ? (uint32_t)arg1 : (uint32_t)-1;
            break;
        }
        case SYS_CHDIR: {
            // arg1 = user path - must resolve to a directory.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            char path[128];
            if (fetch_user_path(path, (const char*)arg1, sizeof(path)) < 0) {
                ret = (uint32_t)-1; break;
            }
            fs_node_t* n = resolve_user_path(cur, path);
            if (!n || n->type != FS_DIRECTORY) { ret = (uint32_t)-2; break; }
            cur->cwd = n;
            ret = 0;
            break;
        }
        case SYS_TIMES: {
            // arg1 = user struct tms {utime,stime,cutime,cstime} - we don't
            // account per-process CPU time, so report elapsed ticks since
            // boot in utime as well as in the return value (clock() reads
            // the struct fields - leaving them zero froze GUI timers).
            uint32_t tms[4] = { timer_ticks, 0, 0, 0 };
            if (arg1 && !copy_to_user((void*)arg1, tms, sizeof(tms))) {
                ret = (uint32_t)-1; break;
            }
            ret = timer_ticks;
            break;
        }
        case SYS_GETTIMEOFDAY: {
            // arg1 = user struct timeval {sec,usec} - wall clock from RTC.
            if (!arg1) { ret = (uint32_t)-1; break; }
            rtc_time_t t;
            rtc_now(&t);
            uint32_t tv[2] = { t.epoch, (timer_ticks % 100u) * 10000u };
            ret = copy_to_user((void*)arg1, tv, sizeof(tv)) ? 0 : (uint32_t)-1;
            break;
        }
        case SYS_KILL: {
            // arg1 = pid, arg2 = sig. POSIX semantics for sig > 0: post the
            // signal to the target (SIGKILL/SIGSTOP uncatchable). sig == 0
            // preserves the legacy "terminate process" behavior callers
            // relied on before signals existed.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            process_t* target = process_find_by_pid(arg1);
            if (!target || !target->is_user || target->state == PROCESS_STATE_TERMINATED) {
                ret = (uint32_t)-3; break;
            }
            if (target->pid != cur->pid && target->parent_pid != cur->pid &&
                target->shared_pd_owner != cur->pid && !(cur->capabilities & PROCESS_CAP_CONTROL)) {
                ret = (uint32_t)-1; break;
            }
            if (arg2 > 0) {
                if (arg2 >= NSIG) { ret = (uint32_t)-22; break; }
                if (arg2 == SIGKILL) {
                    // Same as legacy terminate, but routed so a caught-else
                    // invariant stays: SIGKILL reaps without user return.
                    const process_t* tbl = process_get_table();
                    int found = 0;
                    for (int i = 1; i < process_get_table_count(); i++)
                        if (tbl[i].pid == arg1 && tbl[i].is_user &&
                            tbl[i].state != PROCESS_STATE_TERMINATED) { found = 1; break; }
                    if (!found) { ret = (uint32_t)-3; break; }
                }
                ret = (uint32_t)sig_send(arg1, (int)arg2);
                break;
            }
            const process_t* tbl = process_get_table();
            process_t* victim = 0;
            for (int i = 1; i < process_get_table_count(); i++) {
                process_t* p = (process_t*)&tbl[i];
                if (p->pid == arg1 && p->state != PROCESS_STATE_TERMINATED) {
                    victim = p;
                    break;
                }
            }
            if (!victim || !victim->is_user) { ret = (uint32_t)-3; break; }  // -ESRCH
            if (arg1 == cur->pid) {
                // kill(self) must not return to a now-dead process - switch
                // away exactly like SYS_PROCESS_EXIT.
                cur->exit_code = (int32_t)(0x40000000u | 9u);      // SIGKILL-encoded
                process_kill_current();
                regs->eax = ret;
                return process_switch(regs);
            }
            process_terminate(arg1);
            ret = 0;
            break;
        }
        case SYS_SPAWN: {
            // arg1 = path (user str), arg2 = argline (user str, may be 0)
            // -> child pid, or -1. Only ring-3 processes may spawn.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            char spath[64], sargs[128];
            int spn = copy_string_from_user(spath, (const char*)arg1, sizeof(spath));
            if (spn < 0 || spn >= (int)sizeof(spath) - 1) { ret = (uint32_t)-14; break; }
            sargs[0] = 0;
            if (arg2) {
                int san = copy_string_from_user(sargs, (const char*)arg2, sizeof(sargs));
                // A full buffer means the arg line was silently truncated -
                // reject it rather than run the app on garbled argv.
                if (san < 0 || san >= (int)sizeof(sargs) - 1) { ret = (uint32_t)-14; break; }
            }
            fs_node_t* f = resolve_user_path(cur, spath);
            int pid = -1;
            if (f) {
                extern int gemini_exe_load_args(fs_node_t*, const char*);
                pid = gemini_exe_load_args(f, sargs[0] ? sargs : 0);
                if (pid > 0) {
                    process_t* child = process_find_by_pid((uint32_t)pid);
                    if (child) child->capabilities &= cur->capabilities;
                }
            }
            if (pid > 0) {
                process_t* child = process_find_by_pid((uint32_t)pid);
                if (child) {
                    child->parent_pid = cur->pid;
                    child->console_win = cur->console_win;
                }
                ret = (uint32_t)pid;
            } else {
                ret = (uint32_t)-1;
            }
            break;
        }
        case SYS_SPAWN2:
        case SYS_SPAWN3:
        case SYS_SPAWN_DEBUG: {
            // SYS_SPAWN + fd grafting: arg3/arg4 are parent's fd numbers to
            // plant as the child's stdin/stdout (0xFFFFFFFF = keep console).
            // SYS_SPAWN3 additionally reads regs->edi as the child's stderr
            // fd (slot 2) - a separate number because prebuilt spawn2
            // binaries leave garbage in edi, so SPAWN2 must never read it.
            // This is what makes shell pipelines/redirects work.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            char spath[64], sargs[128];
            int spn = copy_string_from_user(spath, (const char*)arg1, sizeof(spath));
            if (spn < 0 || spn >= (int)sizeof(spath) - 1) { ret = (uint32_t)-14; break; }
            sargs[0] = 0;
            if (arg2) {
                int san = copy_string_from_user(sargs, (const char*)arg2, sizeof(sargs));
                if (san < 0 || san >= (int)sizeof(sargs) - 1) { ret = (uint32_t)-14; break; }
            }
            uint32_t in_fd = arg3, out_fd = arg4;
            uint32_t err_fd = (num == SYS_SPAWN3 || num == SYS_SPAWN_DEBUG) ? regs->edi : 0xFFFFFFFF;
            if (in_fd != 0xFFFFFFFF &&
                (in_fd >= PROC_MAX_FDS || !cur->fd_table[in_fd].in_use)) { ret = (uint32_t)-9; break; }
            if (out_fd != 0xFFFFFFFF &&
                (out_fd >= PROC_MAX_FDS || !cur->fd_table[out_fd].in_use)) { ret = (uint32_t)-9; break; }
            if (err_fd != 0xFFFFFFFF &&
                (err_fd >= PROC_MAX_FDS || !cur->fd_table[err_fd].in_use)) { ret = (uint32_t)-9; break; }
            fs_node_t* f = resolve_user_path(cur, spath);
            int pid = -1;
            if (f) {
                extern int gemini_exe_load_args(fs_node_t*, const char*);
                pid = gemini_exe_load_args(f, sargs[0] ? sargs : 0);
                if (pid > 0) {
                    process_t* child = process_find_by_pid((uint32_t)pid);
                    if (child) child->capabilities &= cur->capabilities;
                }
            }
            if (pid <= 0) { ret = (uint32_t)-1; break; }
            process_t* child = process_find_by_pid((uint32_t)pid);
            if (!child) { ret = (uint32_t)pid; break; }
            child->parent_pid = cur->pid;
            child->console_win = cur->console_win;
            if (num == SYS_SPAWN_DEBUG) { child->debug_owner = cur->pid; child->debug_step = 1; }
            const uint32_t graft[3] = {in_fd, out_fd, err_fd};
            for (int slot = 0; slot < 3; slot++) {
                uint32_t src = graft[slot];
                if (src == 0xFFFFFFFF) continue;
                proc_fd_t* sfd = &cur->fd_table[src];
                if (child->fd_table[slot].in_use) {
                    extern void posix_fd_release(proc_fd_t*);
                    posix_fd_release(&child->fd_table[slot]);
                }
                child->fd_table[slot] = *sfd;
                child->fd_table[slot].is_console = 0;
                if (sfd->is_pipe && sfd->node_handle < MAX_PIPES) {
                    if (sfd->pipe_write) pipes[sfd->node_handle].w_ends++;
                    else pipes[sfd->node_handle].r_ends++;
                }
            }
            ret = (uint32_t)pid;
            break;
        }
        case SYS_STDIN_RELEASE:
            process_release_stdin();
            ret = 0;
            break;
        case SYS_WAIT: {
            // arg1 = pid -> exit code (>= 0) when reaped, -EAGAIN while
            // the child still runs, -ESRCH if it never existed.
            // pid == -1: reap ANY child (posix waitpid(-1)); arg2 is a user
            // uint32_t* receiving the reaped pid. -ECHILD when childless.
            if (arg1 == (uint32_t)-1) {
                process_t* curw = process_get_current();
                if (!curw) { ret = (uint32_t)-3; break; }
                int32_t code = 0;
                uint32_t rp = 0;
                int r = process_wait_status_any(curw->pid, &code, &rp);
                if (r == 0) {
                    uint32_t rp2 = rp;
                    if (arg2) copy_to_user((void*)arg2, &rp2, 4);
                    ret = (uint32_t)code;
                } else {
                    ret = (r == -1) ? (uint32_t)-11 : (uint32_t)-10;
                }
                break;
            }
            int32_t code = 0;
            int r = process_wait_status(arg1, &code);
            ret = (r == 0) ? (uint32_t)code : (r == -1) ? (uint32_t)-11 : (uint32_t)-3;
            break;
        }
        case SYS_FORK:
            ret = process_fork(regs);
            break;
        case SYS_THREAD_CREATE:
            ret = process_thread_create(arg1, arg2, arg3);
            break;
        case SYS_EXECVE: {
            // execve(path, argv, envp): copy path+argv out of the doomed
            // user image, resolve (cwd-relative, .ELF-implicit), and rebuild
            // the process image in place. envp is currently ignored - the
            // fixed environment applies (documented elf_execve behavior).
            process_t* xcur = process_get_current();
            if (!xcur || !xcur->is_user) { ret = (uint32_t)-1; break; }
            static char xpath[256];
            if (copy_string_from_user(xpath, (const char*)arg1, sizeof(xpath)) < 0) {
                ret = (uint32_t)-14; break;                 // -EFAULT
            }
            fs_node_t* xn = resolve_user_path(xcur, xpath);
            if (!xn || xn->type != FS_FILE) { ret = (uint32_t)-2; break; }  // -ENOENT
            static char xargs[24][128];
            const char* xargv[25];
            int xac = 0;
            if (arg2) {
                for (; xac < 24; xac++) {
                    uint32_t xp;
                    if (!copy_from_user(&xp, (const void*)(arg2 + xac * 4), 4)) break;
                    if (!xp) break;
                    if (copy_string_from_user(xargs[xac], (const char*)xp,
                                              sizeof(xargs[0])) < 0) break;
                    xargv[xac] = xargs[xac];
                }
            }
            if (!xac) { xargs[0][0] = 0; xargv[0] = xargs[0]; xac = 1; }
            xargv[xac] = 0;
            extern int elf_execve(process_t*, fs_node_t*, const char* const*, registers_t*);
            int xr = elf_execve(xcur, xn, xargv, regs);
            ret = (uint32_t)xr;
            break;
        }
        case SYS_MAP_LOW_PAGE: {
            // winebox: map one zeroed user-writable page at a fixed low VA
            // (below USER_BASE) for the fake TEB/PEB - flat-fs makes fs:[x]
            // land there. arg1 = VA (must be page-aligned, < 16MB).
            process_t* cur2 = process_get_current();
            if (!cur2 || !cur2->is_user) { ret = (uint32_t)-1; break; }
            // Only PDEs 0-3 are private per-process clones. Low pages at or
            // above 16MB would be written into the SHARED identity page
            // tables and corrupt the kernel physical map (same failure class
            // as the sendfile scratch-page bug).
            // Only the TEB and PEB pages may replace low identity mappings.
            if (arg1 != 0 && arg1 != PAGE_SIZE) { ret = (uint32_t)-22; break; }
            uint32_t* pd = (uint32_t*)process_get_page_directory();
            uint32_t pde = pd[arg1 >> 22];
            if (pde & PAGE_PRESENT) {
                uint32_t* pt = (uint32_t*)(pde & 0xFFFFF000u);
                if (pt[(arg1 >> 12) & 0x3FF] & PAGE_USER) {
                    ret = (uint32_t)-17; break;
                }
            }
            uint32_t phys = (uint32_t)pmm_alloc_page();
            if (!phys) { ret = (uint32_t)-12; break; }
            // These low VAs sit under PDEs 0-3, which are supervisor-flagged
            // private clones of the kernel identity page tables - promote the PDE to
            // PAGE_USER (per-PTE U/S still gates; only the mapped page
            // becomes ring-3 reachable).
            pd[arg1 >> 22] |= PAGE_USER;
            map_page_for_directory(pd, arg1, phys, PAGE_RW | PAGE_USER);
            __asm__ volatile("invlpg (%0)" :: "r"(arg1) : "memory");
            memset((void*)arg1, 0, PAGE_SIZE);
            ret = 0;
            break;
        }
        case SYS_PROC_LIST: {
            // arg1 = user sys_proc_ent_t[] buffer, arg2 = max entries.
            // Copies live-process rows; returns entries written.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            const process_t* tbl = process_get_table();
            int n = process_get_table_count();
            uint32_t written = 0;
            for (int i = 0; i < n && written < arg2; i++) {
                if (tbl[i].pid == 0 || tbl[i].state == PROCESS_STATE_TERMINATED)
                    continue;
                sys_proc_ent_t e;
                memset(&e, 0, sizeof(e));
                e.pid = tbl[i].pid;
                e.state = (uint8_t)tbl[i].state;
                e.is_user = tbl[i].is_user;
                memcpy(e.name, tbl[i].name, PROCESS_NAME_LEN);
                e.name[PROCESS_NAME_LEN - 1] = 0;
                if (!copy_to_user((void*)(arg1 + written * sizeof(e)), &e, sizeof(e)))
                    break;
                written++;
            }
            ret = written;
            break;
        }
        case SYS_RTC_TIME: {
            // arg1 = user rtc_time_t* - wall clock + epoch seconds.
            rtc_time_t t;
            rtc_now(&t);
            ret = copy_to_user((void*)arg1, &t, sizeof(t)) ? 0 : (uint32_t)-1;
            break;
        }
#ifdef NETWORK_ENABLED
        case SYS_DEBUG: {
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            if (arg1 == 0) {
                // Cooperative checkpoint. Stop at explicit breakpoints or in step mode.
                process_t* owner = process_find_by_pid(cur->debug_owner);
                if (!cur->debug_owner || !owner || owner->state == PROCESS_STATE_TERMINATED ||
                    (!cur->debug_step && !regs->edi)) { ret = 0; break; }
                char name[32];
                int n = copy_string_from_user(name, (const char*)arg2, sizeof(name));
                if (n < 0 || n >= (int)sizeof(name) - 1) { ret = (uint32_t)-14; break; }
                memset(cur->debug_name, 0, sizeof(cur->debug_name));
                memcpy(cur->debug_name, name, n + 1);
                cur->debug_value = (int32_t)arg3; cur->debug_line = arg4;
                cur->debug_stopped = 1; cur->state = PROCESS_STATE_STOPPED;
                regs->eax = 0;
                return signal_on_return((registers_t*)process_switch(regs));
            }
            process_t* target = process_find_by_pid(arg2);
            if (!target || target->debug_owner != cur->pid || target->parent_pid != cur->pid ||
                target->state == PROCESS_STATE_TERMINATED) { ret = (uint32_t)-3; break; }
            if (arg1 == 1) {
                struct { uint32_t stopped, line; int32_t value; char name[32]; } info;
                info.stopped = target->debug_stopped; info.line = target->debug_line;
                info.value = target->debug_value;
                memcpy(info.name, target->debug_name, sizeof(info.name));
                ret = copy_to_user((void*)arg3, &info, sizeof(info)) ? 0 : (uint32_t)-14;
            } else if (arg1 == 2 && target->debug_stopped) {
                target->debug_step = arg3 != 0; target->debug_stopped = 0;
                target->state = PROCESS_STATE_READY; ret = 0;
            } else ret = (uint32_t)-22;
            break;
        }
        case SYS_PRIVATE_DIR: {
            process_t* cur = process_get_current();
            char path[45] = "/APPPRIVATE/";
            if (!cur || !cur->is_user || !cur->app_id_valid) { ret = (uint32_t)-1; break; }
            if (arg2 < sizeof(path) || !user_mem_check_write((void*)arg1, sizeof(path))) {
                ret = (uint32_t)-14; break;
            }
            char name[33]; app_id_name(cur, name);
            fs_node_t* root = fs_get_root();
            fs_node_t* priv = root ? fs_find_child(root, "APPPRIVATE") : 0;
            if (!priv && root) priv = fs_create_dir(root, "APPPRIVATE");
            if (!priv || priv->type != FS_DIRECTORY) { ret = (uint32_t)-12; break; }
            fs_node_t* own = fs_find_child(priv, name);
            if (!own) {
                own = fs_create_dir(priv, name);
                if (own) fs_sync();
            }
            if (!own || own->type != FS_DIRECTORY) { ret = (uint32_t)-12; break; }
            memcpy(path + 12, name, sizeof(name));
            ret = copy_to_user((void*)arg1, path, sizeof(path)) ? 0 : (uint32_t)-14;
            break;
        }
        case SYS_NET_DIAG: {
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            if (arg1 != GK_NET_STATUS && !(cur->capabilities & PROCESS_CAP_NETWORK)) {
                ret = (uint32_t)-1; break;
            }
            if (arg1 >= 4 && !(cur->capabilities & PROCESS_CAP_CONTROL)) {
                ret = (uint32_t)-1; break;
            }
            if (arg1 == GK_NET_STATUS) {
                network_config_t cfg;
                gk_net_status_t status;
                network_get_config(&cfg);
                status.ready = network_is_ready();
                status.ip = cfg.ip; status.gateway = cfg.gateway;
                status.dns = cfg.dns; status.netmask = cfg.netmask;
                ethernet_get_counters(&status.rx_frames, &status.tx_frames,
                                      &status.rx_bytes, &status.tx_bytes);
                ret = copy_to_user((void*)arg2, &status, sizeof(status)) ? 0 : (uint32_t)-14;
            } else if (arg1 == GK_NET_PING_START) {
                if (!network_is_ready()) ret = (uint32_t)-19;
                else if (network_ping_diagnostic(arg2) != 0) ret = (uint32_t)-16;
                else { diag_ping_owner = cur->pid; ret = 0; }
            } else if (arg1 == GK_NET_PING_STATUS) {
                if (diag_ping_owner != cur->pid) { ret = (uint32_t)-1; break; }
                gk_ping_status_t status = {(uint32_t)network_get_ping_status(), network_ping_elapsed()};
                ret = copy_to_user((void*)arg2, &status, sizeof(status)) ? 0 : (uint32_t)-14;
            } else if (arg1 == GK_NET_PING_CANCEL) {
                if (diag_ping_owner != cur->pid) { ret = (uint32_t)-1; break; }
                network_ping_clear(); diag_ping_owner = -1; ret = 0;
            } else if (arg1 == 4) {
                ret = dhcp_start() == 0 ? 0 : (uint32_t)-16;
            } else if (arg1 == 5) {
                ret = (uint32_t)dhcp_state();
            } else if (arg1 == 6) {
                dhcp_stop(); ret = 0;
            } else if (arg1 == 7 || arg1 == 8) {
                ret = dhcp_set_persistent(arg1 == 7) == 0 ? 0 : (uint32_t)-5;
            } else if (arg1 == 9) {
                ret = (uint32_t)dhcp_persistent_enabled();
            } else ret = (uint32_t)-22;
            break;
        }
        case SYS_SOCK_SOCKET: {
            // arg1 = af, arg2 = type - AF_INET(2) with SOCK_STREAM(1) or
            // SOCK_DGRAM(2).
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            if (!(cur->capabilities & PROCESS_CAP_NETWORK)) { ret = (uint32_t)-1; break; }
            if (arg1 != 2 || (arg2 != 1 && arg2 != 2)) { ret = (uint32_t)-97; break; }
            int fdno = proc_fd_alloc(cur);
            if (fdno < 0) { ret = (uint32_t)-24; break; }              // -EMFILE
            proc_fd_t* fde = &cur->fd_table[fdno];
            memset(fde, 0, sizeof(*fde));
            fde->in_use = 1;
            fde->is_socket = 1;
            fde->sock_dgram = (arg2 == 2) ? 1 : 0;
            fde->node_handle = 0;      // no conn/slot until connect()/bind()
            ret = (uint32_t)fdno;
            break;
        }
        case SYS_SOCK_BIND: {
            // arg1 = fd, arg2 = user sockaddr_in - only the port matters on
            // a single-homed stack; addr must be INADDR_ANY or our IP.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use || !fd->is_socket) { ret = (uint32_t)-9; break; }
            if (fd->sock_port || fd->node_handle) { ret = (uint32_t)-22; break; } // -EINVAL
            struct { uint16_t fam, port; uint32_t addr; uint8_t pad[8]; } sa;
            memset(&sa, 0, sizeof(sa));
            if (!copy_from_user(&sa, (const void*)arg2, 8)) { ret = (uint32_t)-14; break; }
            uint16_t port = util_ntohs(sa.port);
            if (!port) { ret = (uint32_t)-22; break; }
            int addr_in_use = 0;
            if (fd->sock_dgram) {
                for (int i = 0; i < SOCK_UDP_MAX; i++)
                    if (sock_udp[i].in_use && sock_udp[i].port == port) addr_in_use = 1;
                if (addr_in_use) { ret = (uint32_t)-98; break; }  // -EADDRINUSE
                int slot = -1;
                for (int i = 0; i < SOCK_UDP_MAX; i++)
                    if (!sock_udp[i].in_use) { slot = i; break; }
                if (slot < 0) { ret = (uint32_t)-105; break; }  // -ENOBUFS
                sock_udp_t* u = &sock_udp[slot];
                memset(u, 0, sizeof(*u));
                u->in_use = 1;
                u->owner_pid = cur->pid;
                u->port = port;
                udp_register_handler(port, sock_udp_rx);
                fd->sock_port = port;
                fd->node_handle = (uint32_t)(slot + 1);
            } else {
                // Stream: bind is just a port reservation; tcp_listen claims
                // it for real in LISTEN. Reject obvious conflicts.
                for (int i = 0; i < SOCK_MAX_LISTEN; i++)
                    if (sock_listeners[i].in_use && sock_listeners[i].port == port)
                        addr_in_use = 1;
                if (addr_in_use) { ret = (uint32_t)-98; break; }
                fd->sock_port = port;
            }
            ret = 0;
            break;
        }
        case SYS_SOCK_LISTEN: {
            // arg1 = fd, arg2 = backlog (ignored - pending queue is fixed).
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use || !fd->is_socket || fd->sock_dgram || fd->socket_listener)
                { ret = (uint32_t)-9; break; }
            if (fd->node_handle) { ret = (uint32_t)-22; break; }  // already connected
            if (!fd->sock_port) { ret = (uint32_t)-22; break; }  // must bind first
            int slot = -1;
            for (int i = 0; i < SOCK_MAX_LISTEN; i++)
                if (!sock_listeners[i].in_use) { slot = i; break; }
            if (slot < 0) { ret = (uint32_t)-105; break; }
            sock_listen_t* sl = &sock_listeners[slot];
            memset(sl, 0, sizeof(*sl));
            int lid = tcp_listen(fd->sock_port, NULL, sock_accept_cb, sl);
            if (lid < 0) { ret = (uint32_t)-105; break; }
            sl->in_use = 1;
            sl->owner_pid = cur->pid;
            sl->tcp_listener_id = lid;
            sl->port = fd->sock_port;
            fd->socket_listener = 1;
            fd->node_handle = (uint32_t)(slot + 1);
            ret = 0;
            break;
        }
        case SYS_SOCK_ACCEPT: {
            // arg1 = fd - listener socket -> new connected fd.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use || !fd->is_socket || !fd->socket_listener)
                { ret = (uint32_t)-9; break; }
            int slot = (int)fd->node_handle - 1;
            if (slot < 0 || slot >= SOCK_MAX_LISTEN || !sock_listeners[slot].in_use)
                { ret = (uint32_t)-9; break; }
            sock_listen_t* sl = &sock_listeners[slot];
            ret = (uint32_t)-11;                       // -EAGAIN if nothing pending
            while (sl->npending > 0) {
                uint32_t tag = sl->pending[0];
                sl->npending--;
                memmove(sl->pending, sl->pending + 1,
                        (uint32_t)sl->npending * sizeof(uint32_t));
                int cid = tcp_conn_from_tag(tag);
                if (cid < 0) continue;              // conn died pre-accept
                int nfd = proc_fd_alloc(cur);
                if (nfd < 0) { tcp_close(cid); ret = (uint32_t)-24; break; }
                proc_fd_t* fde = &cur->fd_table[nfd];
                memset(fde, 0, sizeof(*fde));
                fde->in_use = 1;
                fde->is_socket = 1;
                fde->node_handle = tag;
                ret = (uint32_t)nfd;
                break;
            }
            break;
        }
        case SYS_SOCK_SENDTO: {
            // arg1 = fd, arg2 = buf, arg3 = len, arg4 = sockaddr_in*.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use || !fd->is_socket) { ret = (uint32_t)-9; break; }
            if (!fd->sock_dgram) { ret = (uint32_t)-22; break; }
            int slot = (int)fd->node_handle - 1;
            if (slot < 0 || slot >= SOCK_UDP_MAX || !sock_udp[slot].in_use)
                { ret = (uint32_t)-22; break; }              // not bound
            struct { uint16_t fam, port; uint32_t addr; uint8_t pad[8]; } sa;
            memset(&sa, 0, sizeof(sa));
            if (!copy_from_user(&sa, (const void*)arg4, 8)) { ret = (uint32_t)-14; break; }
            static uint8_t ubuf[SOCK_UDP_BUFSZ];
            uint32_t n = (arg3 < sizeof(ubuf)) ? arg3 : (uint32_t)sizeof(ubuf);
            if (!copy_from_user(ubuf, (const void*)arg2, n)) { ret = (uint32_t)-14; break; }
            int r = udp_send_packet(util_ntohl(sa.addr), util_ntohs(sa.port),
                                    sock_udp[slot].port, ubuf, (uint16_t)n);
            ret = (r == 0) ? (uint32_t)n : (uint32_t)-5;   // sent length / -EIO
            break;
        }
        case SYS_SOCK_RECVFROM: {
            // arg1 = fd, arg2 = buf, arg3 = len, arg4 = sockaddr_out*.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use || !fd->is_socket) { ret = (uint32_t)-9; break; }
            if (!fd->sock_dgram) { ret = (uint32_t)-22; break; }
            int slot = (int)fd->node_handle - 1;
            if (slot < 0 || slot >= SOCK_UDP_MAX || !sock_udp[slot].in_use)
                { ret = (uint32_t)-22; break; }
            sock_udp_t* u = &sock_udp[slot];
            if (u->tail == u->head) { ret = (uint32_t)-11; break; }  // -EAGAIN
            sock_udp_dgram_t* d = &u->q[u->tail];
            u->tail = (u->tail + 1) % SOCK_UDP_QLEN;
            uint32_t n = (arg3 < d->len) ? arg3 : d->len;
            if (!copy_to_user((void*)arg2, d->data, n)) { ret = (uint32_t)-14; break; }
            if (arg4) {
                struct { uint16_t fam, port; uint32_t addr; uint8_t pad[8]; } sa;
                memset(&sa, 0, sizeof(sa));
                sa.fam = 2;
                sa.port = util_htons(d->port);
                sa.addr = util_htonl(d->ip);
                if (!copy_to_user((void*)arg4, &sa, 8)) { ret = (uint32_t)-14; break; }
            }
            ret = n;
            break;
        }
        case SYS_SOCK_GETNAME: {
            // arg1 = fd, arg2 = which (0 = local, 1 = peer), arg3 = sockaddr_out*.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use || !fd->is_socket) { ret = (uint32_t)-9; break; }
            struct { uint16_t fam, port; uint32_t addr; uint8_t pad[8]; } sa;
            memset(&sa, 0, sizeof(sa));
            sa.fam = 2;
            if (arg2) {                                 // peer
                int cid = tcp_conn_from_tag(fd->node_handle);
                uint32_t ip = 0; uint16_t port = 0;
                if (cid < 0 || tcp_conn_addrs(cid, &ip, &port, NULL) < 0)
                    { ret = (uint32_t)-107; break; }    // -ENOTCONN
                sa.port = util_htons(port);
                sa.addr = util_htonl(ip);
            } else {                                    // local
                network_config_t cfg;
                network_get_config(&cfg);
                sa.addr = util_htonl(cfg.ip);
                if (fd->sock_dgram)
                    sa.port = util_htons(fd->sock_port);
                else {
                    int cid = tcp_conn_from_tag(fd->node_handle);
                    uint16_t lp = fd->sock_port;
                    if (cid >= 0) tcp_conn_addrs(cid, NULL, NULL, &lp);
                    sa.port = util_htons(lp);
                }
            }
            if (!copy_to_user((void*)arg3, &sa, 8)) { ret = (uint32_t)-14; break; }
            ret = 0;
            break;
        }
        case SYS_SOCK_SHUTDOWN: {
            // arg1 = fd, arg2 = how - full close only; SHUT_RD is a no-op
            // since reads already return EOF when the conn dies.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use || !fd->is_socket) { ret = (uint32_t)-9; break; }
            int cid = tcp_conn_from_tag(fd->node_handle);
            if (cid < 0) { ret = (uint32_t)-107; break; }   // -ENOTCONN
            if (fd->is_tls) tsock_release(fd); else tcp_close(cid);
            ret = 0;
            break;
        }
        case SYS_SOCK_TLS_CONNECT: {
            // arg1 = connected TCP fd, arg2 = user hostname* (for SNI + cert
            // validation). Poll-style like connect(): -EAGAIN while the
            // handshake runs, 0 once TLS is established, -errno on failure.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use || !fd->is_socket || fd->socket_listener ||
                fd->sock_dgram || !fd->node_handle) { ret = (uint32_t)-9; break; } // -EBADF
            int cid = tcp_conn_from_tag(fd->node_handle);
            if (cid < 0) { ret = (uint32_t)-9; break; }
            if (!fd->is_tls) {
                if (tcp_conn_state(cid) != TCP_ESTABLISHED) { ret = (uint32_t)-22; break; } // -EINVAL: connect() first
                if (tsock.in_use || tls_is_active()) { ret = (uint32_t)-16; break; }        // -EBUSY
                char host[64];
                if (copy_string_from_user(host, (const char*)arg2, sizeof(host)) < 0) {
                    ret = (uint32_t)-14; break;
                }
                host[sizeof(host) - 1] = 0;
                // Any plaintext the peer pushed before the handshake would be
                // fed to BearSSL as ciphertext - discard it first.
                uint8_t drop[256];
                while (tcp_recv(cid, drop, (uint16_t)sizeof(drop)) > 0) { }
                uint32_t ip = 0; uint16_t port = 0;
                tcp_conn_addrs(cid, &ip, &port, NULL);
                memset(&tsock, 0, sizeof(tsock));
                tsock.in_use = 1;
                tsock.conn_tag = fd->node_handle;
                tsock.owner_pid = cur->pid;
                tcp_set_callbacks(cid, tsock_on_cipher_data, tsock_on_cipher_event, 0);
                fd->is_tls = 1;
                if (tls_connect(host, ip, port, cid, tsock_on_plain,
                                tsock_on_tls_event, 0) != 0 && !tls_is_active()) {
                    tsock_release(fd);
                    ret = (uint32_t)-71;      // -EPROTO: handshake failed at start
                    break;
                }
                ret = (uint32_t)-11;          // -EAGAIN - handshake in flight
                break;
            }
            // Polling path - packets arrive via the cipher callback; these
            // drive retransmits and engine state between them.
            tcp_poll();
            tls_poll();
            if (tls_is_established()) { ret = 0; break; }
            if (!tls_is_active() || tsock.eof) { ret = (uint32_t)-71; break; } // -EPROTO
            ret = (uint32_t)-11;
            break;
        }
        case SYS_SOCK_SELECT: {
            // arg1 = nfds (<=16), arg2 = user read-mask*, arg3 = user write-mask*.
            // Poll-only readiness - the runtime retries around sleeps.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            uint32_t nfd = (arg1 > PROC_MAX_FDS) ? PROC_MAX_FDS : arg1;
            uint32_t rmask = 0, wmask = 0;
            if (arg2 && !copy_from_user(&rmask, (const void*)arg2, 4)) { ret = (uint32_t)-14; break; }
            if (arg3 && !copy_from_user(&wmask, (const void*)arg3, 4)) { ret = (uint32_t)-14; break; }
            uint32_t r_out = 0, w_out = 0;
            int nready = 0;
            for (uint32_t i = 0; i < nfd; i++) {
                proc_fd_t* fd = &cur->fd_table[i];
                int rd = 0, wr = 0;
                if (!fd->in_use) { rd = wr = 1; }              // bad fd -> report
                else if (fd->is_socket && fd->socket_listener) {
                    int slot = (int)fd->node_handle - 1;
                    rd = (slot >= 0 && slot < SOCK_MAX_LISTEN &&
                          sock_listeners[slot].in_use && sock_listeners[slot].npending);
                } else if (fd->is_socket && fd->sock_dgram) {
                    int slot = (int)fd->node_handle - 1;
                    rd = (slot >= 0 && slot < SOCK_UDP_MAX &&
                          sock_udp[slot].in_use && sock_udp[slot].tail != sock_udp[slot].head);
                    wr = (slot >= 0);
                } else if (fd->is_socket) {
                    int cid = tcp_conn_from_tag(fd->node_handle);
                    int st = (cid >= 0) ? tcp_conn_state(cid) : -1;
                    if (fd->is_tls) {
                        tcp_poll();
                        tls_poll();
                        rd = (tsock.head != tsock.tail) || tsock.eof || (cid < 0);
                        wr = tls_is_established() || (cid < 0);
                    } else {
                        rd = (cid < 0) || (tcp_rx_pending(cid) > 0) ||
                             (st == TCP_CLOSE_WAIT);
                        wr = (st == TCP_ESTABLISHED) || (cid < 0);
                    }
                } else if (fd->is_pipe) {
                    kpipe_t* p = &pipes[fd->node_handle];
                    if (fd->pipe_write) wr = pipe_space(p) > 0 || !p->r_ends;
                    else                rd = pipe_bytes(p) > 0 || !p->w_ends;
                } else if (fd->is_console && i == 0) {
                    rd = posix_stdin_has_data() || cur->stdin_eof;
                    wr = 1;
                } else if (fd->is_console) {
                    wr = 1;
                } else {
                    rd = 1;                                  // regular file
                    wr = (fd->accmode != 0);
                }
                if ((rmask & (1u << i)) && rd) { r_out |= 1u << i; nready++; }
                if ((wmask & (1u << i)) && wr) { w_out |= 1u << i; nready++; }
            }
            if (arg2 && !copy_to_user((void*)arg2, &r_out, 4)) { ret = (uint32_t)-14; break; }
            if (arg3 && !copy_to_user((void*)arg3, &w_out, 4)) { ret = (uint32_t)-14; break; }
            ret = (uint32_t)nready;
            break;
        }
        case SYS_SOCK_CONNECT: {
            // arg1 = fd, arg2 = user sockaddr_in {fam, port, addr}.
            // EAGAIN while SYN_SENT, 0 on ESTABLISHED, -ECONNREFUSED on fail.
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use || !fd->is_socket || fd->socket_listener ||
                fd->sock_dgram) { ret = (uint32_t)-9; break; } // -EBADF
            if (!fd->node_handle) {
                struct { uint16_t fam, port; uint32_t addr; uint8_t pad[8]; } sa;
                memset(&sa, 0, sizeof(sa));
                if (!copy_from_user(&sa, (const void*)arg2, 8)) { ret = (uint32_t)-14; break; }
                uint32_t ip = util_ntohl(sa.addr);
                uint16_t port = util_ntohs(sa.port);
                int cid = tcp_connect(ip, port, NULL, NULL, NULL);
                if (cid < 0) { ret = (uint32_t)-105; break; }   // -ENOBUFS
                fd->node_handle = tcp_conn_tag(cid);
                ret = (uint32_t)-11;   // -EAGAIN - handshake in flight
                break;
            }
            int cid = tcp_conn_from_tag(fd->node_handle);
            if (cid < 0) { ret = (uint32_t)-111; break; }       // -ECONNREFUSED (slot died)
            int st = tcp_conn_state(cid);
            ret = (st == TCP_ESTABLISHED) ? 0
                : (st == TCP_SYN_SENT)    ? (uint32_t)-11
                : (uint32_t)-111;                             // refused/reset
            break;
        }
        case SYS_SOCK_SEND: {
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use || !fd->is_socket || fd->socket_listener ||
                fd->sock_dgram || !fd->node_handle) { ret = (uint32_t)-9; break; }
            int cid = tcp_conn_from_tag(fd->node_handle);
            if (cid < 0) { sig_send(cur->pid, SIGPIPE); ret = (uint32_t)-32; break; }  // -EPIPE
            static uint8_t sbuf[TCP_RX_BUF_SIZE];
            uint32_t n = (arg3 < sizeof(sbuf)) ? arg3 : (uint32_t)sizeof(sbuf);
            if (!copy_from_user(sbuf, (const void*)arg2, n)) { ret = (uint32_t)-14; break; }
            if (fd->is_tls) {
                int tr = tls_send(sbuf, (uint16_t)n);
                if (tr < 0) sig_send(cur->pid, SIGPIPE);
                ret = (tr >= 0) ? n : (uint32_t)-32;            // -EPIPE
                break;
            }
            int r = tcp_send(cid, sbuf, (uint16_t)n);
            // POSIX send() returns payload bytes - tcp_send's return is the
            // whole segment (hdr+data), so report n on success.
            if (r < 0) sig_send(cur->pid, SIGPIPE);
            ret = (r >= 0) ? n : (uint32_t)-32;
            break;
        }
        case SYS_SOCK_RECV: {
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            proc_fd_t* fd = &cur->fd_table[arg1];
            if (!fd->in_use || !fd->is_socket || fd->socket_listener ||
                fd->sock_dgram || !fd->node_handle) { ret = (uint32_t)-9; break; }
            static uint8_t rbuf[TCP_RX_BUF_SIZE];
            uint32_t n = (arg3 < sizeof(rbuf)) ? arg3 : (uint32_t)sizeof(rbuf);
            if (fd->is_tls) {
                // Plaintext may outlive the transport: a peer's FIN kills the
                // conn tag but data already decrypted into the ring must
                // still be readable - drain before consulting conn state.
                tcp_poll();
                tls_poll();
                uint32_t got = 0;
                while (got < n && tsock.head != tsock.tail) {
                    rbuf[got++] = tsock.rx[tsock.head];
                    tsock.head = (uint16_t)((tsock.head + 1) % TLS_SOCK_RX);
                }
                if (got > 0) {
                    if (!copy_to_user((void*)arg2, rbuf, got)) { ret = (uint32_t)-14; break; }
                    ret = got;
                } else {
                    ret = tsock.eof ? 0 : (uint32_t)-11;        // EOF / -EAGAIN
                }
                break;
            }
            int cid = tcp_conn_from_tag(fd->node_handle);
            if (cid < 0) { ret = 0; break; }                    // conn died -> EOF
            int r = tcp_recv(cid, rbuf, (uint16_t)n);
            if (r > 0) {
                if (!copy_to_user((void*)arg2, rbuf, (uint32_t)r)) { ret = (uint32_t)-14; break; }
                ret = (uint32_t)r;
            } else {
                int st = tcp_conn_state(cid);
                ret = (st == TCP_CLOSE_WAIT || st < 0) ? 0 : (uint32_t)-11; // EOF / EAGAIN
            }
            break;
        }
        case SYS_SOCK_DNS: {
            if (!process_get_current() ||
                !(process_get_current()->capabilities & PROCESS_CAP_NETWORK)) {
                ret = (uint32_t)-1; break;
            }
            // arg1 = user name*, arg2 = user uint32* (host byte order ip).
            if (sock_dns_state == 1 && (uint32_t)(timer_ticks - sock_dns_start) >= 90u)
                sock_dns_state = 3;
            if (sock_dns_state == 0) {
                char name[64];
                memset(name, 0, sizeof(name));
                if (copy_string_from_user(name, (const char*)arg1, sizeof(name)) < 0) {
                    ret = (uint32_t)-14; break;
                }
                network_config_t cfg;
                network_get_config(&cfg);
                if (!cfg.dns) { ret = (uint32_t)-2; break; }
                sock_dns_result_ip = 0;
                sock_dns_start = timer_ticks;
                sock_dns_state = 1;
                dns_query(name, cfg.dns, sock_dns_cb);
                ret = (uint32_t)-11;
                break;
            }
            if (sock_dns_state == 1) { ret = (uint32_t)-11; break; }
            if (sock_dns_state == 2) {
                if (!copy_to_user((void*)arg2, &sock_dns_result_ip, 4)) {
                    sock_dns_state = 0; ret = (uint32_t)-14; break;
                }
                sock_dns_state = 0;
                ret = 0;
                break;
            }
            sock_dns_state = 0;
            ret = (uint32_t)-2;   // -ENOENT
            break;
        }
#endif
        case SYS_TCGETATTR: {
            // arg1 = fd (must be a console fd), arg2 = lflag word out*
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            if (!cur->fd_table[arg1].in_use || !cur->fd_table[arg1].is_console) {
                ret = (uint32_t)-25; break;   // -ENOTTY
            }
            ret = copy_to_user((void*)arg2, &cur->tty_lflag, 4) ? 0 : (uint32_t)-14;
            break;
        }
        case SYS_TCSETATTR: {
            // arg1 = fd, arg2 = action (ignored), arg3 = lflag word in*
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user || arg1 >= PROC_MAX_FDS) { ret = (uint32_t)-1; break; }
            if (!cur->fd_table[arg1].in_use || !cur->fd_table[arg1].is_console) {
                ret = (uint32_t)-25; break;   // -ENOTTY
            }
            uint32_t lf;
            if (!copy_from_user(&lf, (const void*)arg3, 4)) { ret = (uint32_t)-14; break; }
            cur->tty_lflag = lf & (TTY_ISIG | TTY_ICANON | TTY_ECHO);
            ret = 0;
            break;
        }
        case SYS_APPGET: {
            // arg1 = op, arg2 = string/buffer, arg3 = arg3/len
            // ops: 1=install_pkg(name) 2=pkg_list 3=set_repo(url)
            //      4=get_repo(buf,len) 5=busy 6=install_url(url,name)
            process_t* cur = process_get_current();
            if (!cur || !cur->is_user) { ret = (uint32_t)-1; break; }
            extern int app_install_pkg(const char*, window_t*);
            extern int app_install_from_url(const char*, const char*, window_t*);
            extern int app_pkg_list(window_t*);
            extern int app_set_repo(const char*);
            extern const char* app_get_repo(void);
            extern int app_install_busy(void);
            window_t* w = (window_t*)cur->console_win;
            switch (arg1) {
            case 1: {
                char nm[64];
                if (copy_string_from_user(nm, (const char*)arg2, sizeof(nm)) < 0) { ret = (uint32_t)-14; break; }
                ret = (uint32_t)app_install_pkg(nm, w); break; }
            case 2:
                ret = (uint32_t)app_pkg_list(w); break;
            case 3: {
                char u[96];
                if (copy_string_from_user(u, (const char*)arg2, sizeof(u)) < 0) { ret = (uint32_t)-14; break; }
                ret = (uint32_t)app_set_repo(u); break; }
            case 4: {
                const char* r = app_get_repo();
                uint32_t n = util_strlen(r) + 1;
                if (n > arg3) n = arg3;
                ret = copy_to_user((void*)arg2, r, n) ? 0 : (uint32_t)-14; break; }
            case 5:
                ret = (uint32_t)app_install_busy(); break;
            case 6: {
                char u[192], nm[64];
                if (copy_string_from_user(u, (const char*)arg2, sizeof(u)) < 0) { ret = (uint32_t)-14; break; }
                nm[0] = 0;
                if (arg3 && copy_string_from_user(nm, (const char*)arg3, sizeof(nm)) < 0) { ret = (uint32_t)-14; break; }
                ret = (uint32_t)app_install_from_url(u, nm[0] ? nm : 0, w); break; }
            default:
                ret = (uint32_t)-38; break;   // -ENOSYS
            }
            break;
        }
        default:
            serial_write_string("Unknown syscall: ");
            serial_write_hex(num);
            serial_write_string("\r\n");
            ret = (uint32_t)-38;   // -ENOSYS - callers must not see "success"
            break;
        case SYS_SIGACTION: {
            // sigaction(sig, handler, oldout*) - handler is SIG_DFL(0),
            // SIG_IGN(1), or a user-space function address.
            process_t* p = process_get_current();
            if (!p || arg1 == 0 || arg1 >= NSIG) { ret = (uint32_t)-22; break; }
            if (arg1 == SIGKILL || arg1 == SIGSTOP) { ret = (uint32_t)-22; break; }
            if (arg2 > SIG_IGN && !user_mem_check((const void*)arg2, 1)) { ret = (uint32_t)-14; break; }
            if (arg3 && !copy_to_user((void*)arg3, &p->sig_handlers[arg1], 4)) { ret = (uint32_t)-14; break; }
            p->sig_handlers[arg1] = arg2;
            ret = 0;
            break;
        }
        case SYS_SIGRETURN:
            // The trampoline on the user stack lands here: restore the
            // interrupted context saved at delivery and resume it.
            return signal_sigreturn(regs);
        case SYS_SIGPROCMASK: {
            process_t* p = process_get_current();
            if (!p) { ret = (uint32_t)-1; break; }
            if (arg3 && !copy_to_user((void*)arg3, &p->sig_mask, 4)) { ret = (uint32_t)-14; break; }
            if (arg2) {
                uint32_t set;
                if (!copy_from_user(&set, (const void*)arg2, 4)) { ret = (uint32_t)-14; break; }
                set &= ~SIG_NOMASK_BITS;
                if (arg1 == SIG_BLOCK) p->sig_mask |= set;
                else if (arg1 == SIG_UNBLOCK) p->sig_mask &= ~set;
                else if (arg1 == SIG_SETMASK) p->sig_mask = set;
                else { ret = (uint32_t)-22; break; }
            }
            ret = 0;
            break;
        }
        case SYS_ALARM: {
            process_t* p = process_get_current();
            if (!p) { ret = (uint32_t)-1; break; }
            p->alarm_deadline = arg1 ? timer_ticks + arg1 * 18u : 0;
            ret = 0;
            break;
        }
        case SYS_KBD_INJECT:
            // User programs cannot synthesize global keyboard input.
            ret = (uint32_t)-1;
            break;
        case SYS_PAUSE: {
            process_t* p = process_get_current();
            uint32_t del = p ? (p->sig_pending & ~p->sig_mask) |
                               (p->sig_pending & SIG_NOMASK_BITS) : 0;
            regs->eax = (uint32_t)-4;      // -EINTR whenever we return
            if (del) return signal_on_return(regs);
            if (p) { p->sleep_ticks = 0xFFFFFFFF; p->state = PROCESS_STATE_BLOCKED; }
            return signal_on_return((registers_t*)process_switch(regs));
        }
    }

    regs->eax = ret;
    return signal_on_return(regs);
}

uint32_t syscall_process_yield(registers_t* regs) {
    process_yield();
    return signal_on_return((registers_t*)process_switch(regs));
}

uint32_t syscall_process_sleep(registers_t* regs) {
    process_sleep(regs->ebx);
    return signal_on_return((registers_t*)process_switch(regs));
}

uint32_t syscall_process_exit(registers_t* regs) {
    process_t* cur = process_get_current();
    if (cur) cur->exit_code = (int32_t)(regs->ebx & 0xFF);   // posix: exit codes are 8-bit
    if (cur && cur->console_win) {
        extern void console_window_write(window_t*, const char*, uint32_t);
        static const char msg[] = "\n[process exited]\n";
        console_window_write((window_t*)cur->console_win, msg, sizeof(msg) - 1);
    }
    process_kill_current();
    return process_switch(regs);
}
