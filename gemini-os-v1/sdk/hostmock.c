// Host-side Gemini syscall mock. Build with -DGEMKIT_HOST and link this file
// into host conformance tests. It is intentionally self-contained and uses no
// operating-system services beyond libc memory/string functions.

#include <gemini/hostmock.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define MAX_WINDOWS 8
#define MAX_EVENTS 16
#define MAX_NODES 96
#define MAX_CHILDREN 24
#define MAX_FDS 32
#define MAX_PIPES 8
#define MAX_SOCKS 8
#define PIPE_SIZE 4096
#define TRACE_MAX 512

#define NODE_DIR 1
#define NODE_FILE 2
#define FD_CONSOLE 1
#define FD_FILE 2
#define FD_PIPE 3
#define FD_SOCKET 4

static uint32_t host_neg(int32_t err) { return (uint32_t)(-err); }

typedef struct {
    uint32_t type, d0, d1, d2;
} host_event_t;

typedef struct {
    int used;
    int x, y;
    uint32_t outer_width, outer_height;
    uint32_t width, height;  // drawable content dimensions
    char title[32];
    uint32_t* pixels;
    host_event_t events[MAX_EVENTS];
    int event_head, event_tail;
} host_window_t;

typedef struct {
    int used, type, parent;
    char name[64];
    int children[MAX_CHILDREN];
    int child_count;
    uint8_t* data;
    uint32_t size, capacity;
} host_node_t;

typedef struct {
    int used, type, node, pipe, pipe_write, sock;
    uint32_t offset;
    int append;
} host_fd_t;

typedef struct {
    int used, readers, writers;
    uint8_t data[PIPE_SIZE];
    uint32_t start, count;
} host_pipe_t;

typedef struct {
    int used, type, connected, bound, listening;
    uint8_t rx[2048];
    uint32_t rx_len;
} host_sock_t;

typedef struct {
    host_window_t windows[MAX_WINDOWS];
    host_node_t nodes[MAX_NODES];
    host_fd_t fds[MAX_FDS];
    host_pipe_t pipes[MAX_PIPES];
    host_sock_t socks[MAX_SOCKS];
    uint32_t ticks;
    int initialized;
    char cwd[256];
    int32_t connect_result;
    uint32_t tty_lflag, sig_mask, alarm_deadline;
    char app_repo[96];
    int appdata_node, private_node;
    uint32_t sig_handlers[32];
    uint8_t last_send[1024];
    uint32_t last_send_len;
} host_state_t;

static host_state_t H;
static gk_host_syscall_t trace_log[TRACE_MAX];
static uint32_t trace_len;

#define HOST_PTR_BASE 0x10000000u
#define HOST_PTR_MAX 4096
static const void* host_ptr_table[HOST_PTR_MAX];
static uint32_t host_ptr_count;

uint32_t gk_host_ptr32(const void* ptr) {
    if (!ptr) return 0;
    for (uint32_t i = 0; i < host_ptr_count; i++)
        if (host_ptr_table[i] == ptr) return HOST_PTR_BASE + i;
    if (host_ptr_count >= HOST_PTR_MAX) return 0;
    host_ptr_table[host_ptr_count] = ptr;
    return HOST_PTR_BASE + host_ptr_count++;
}

void* gk_host_ptr(uint32_t token) {
    if (!token) return 0;
    uint32_t index = token - HOST_PTR_BASE;
    if (token >= HOST_PTR_BASE && index < host_ptr_count)
        return (void*)host_ptr_table[index];
    return (void*)(uintptr_t)token;
}

static void free_window(host_window_t* w) {
    free(w->pixels);
    memset(w, 0, sizeof(*w));
}

static void node_clear(host_node_t* n) {
    free(n->data);
    memset(n, 0, sizeof(*n));
}

static int node_new(const char* name, int type, int parent) {
    for (int i = 0; i < MAX_NODES; i++) if (!H.nodes[i].used) {
        host_node_t* n = &H.nodes[i];
        memset(n, 0, sizeof(*n));
        n->used = 1; n->type = type; n->parent = parent;
        snprintf(n->name, sizeof(n->name), "%s", name);
        if (parent >= 0) {
            host_node_t* p = &H.nodes[parent];
            if (p->child_count >= MAX_CHILDREN) return -1;
            p->children[p->child_count++] = i;
        }
        return i;
    }
    return -1;
}

static void host_init(void) {
    for (int i = 0; i < MAX_WINDOWS; i++) free_window(&H.windows[i]);
    for (int i = 0; i < MAX_NODES; i++) node_clear(&H.nodes[i]);
    memset(&H.fds, 0, sizeof(H.fds));
    memset(&H.pipes, 0, sizeof(H.pipes));
    memset(&H.socks, 0, sizeof(H.socks));
    H.ticks = 0; H.connect_result = 0; H.last_send_len = 0;
    H.tty_lflag = GK_TTY_ISIG | GK_TTY_ICANON | GK_TTY_ECHO;
    H.sig_mask = 0; H.alarm_deadline = 0;
    memset(H.sig_handlers, 0, sizeof(H.sig_handlers));
    H.app_repo[0] = 0;
    H.appdata_node = -1; H.private_node = -1;
    strcpy(H.cwd, "/");
    int root = node_new("", NODE_DIR, -1);
    H.appdata_node = node_new("APPDATA", NODE_DIR, root);
    int privroot = node_new("APPPRIVATE", NODE_DIR, root);
    H.private_node = node_new("0123456789ABCDEF0123456789ABCDEF", NODE_DIR, privroot);
    for (int i = 0; i < 3; i++) {
        H.fds[i].used = 1; H.fds[i].type = FD_CONSOLE;
    }
    H.initialized = 1;
}

static void ensure_init(void) {
    if (!H.initialized) host_init();
}

void gk_host_reset(void) {
    host_init();
    gk_host_trace_clear();
}

void gk_host_trace_clear(void) {
    memset(trace_log, 0, sizeof(trace_log));
    trace_len = 0;
}

uint32_t gk_host_trace_count(void) { return trace_len; }

int gk_host_trace_get(uint32_t index, gk_host_syscall_t* out) {
    if (!out || index >= trace_len) return 0;
    *out = trace_log[index];
    return 1;
}

void gk_host_set_ticks(uint32_t ticks) { ensure_init(); H.ticks = ticks; }
void gk_host_advance_ticks(uint32_t ticks) { ensure_init(); H.ticks += ticks; }

static host_window_t* window_from_handle(uint32_t handle) {
    if (handle == 0 || handle > MAX_WINDOWS) return 0;
    host_window_t* w = &H.windows[handle - 1];
    return w->used ? w : 0;
}

int gk_host_push_event(int32_t window, uint32_t type,
                       int32_t d0, int32_t d1, int32_t d2) {
    ensure_init();
    host_window_t* w = window_from_handle((uint32_t)window);
    if (!w) return 0;
    int next = (w->event_head + 1) % MAX_EVENTS;
    if (next == w->event_tail) return 0;
    w->events[w->event_head].type = type;
    w->events[w->event_head].d0 = (uint32_t)d0;
    w->events[w->event_head].d1 = (uint32_t)d1;
    w->events[w->event_head].d2 = (uint32_t)d2;
    w->event_head = next;
    return 1;
}

static int abs_path(const char* path, char* out, size_t cap) {
    if (!path || !*path) return -1;
    if (path[0] == '/') snprintf(out, cap, "%s", path);
    else if (!strcmp(H.cwd, "/")) snprintf(out, cap, "/%s", path);
    else snprintf(out, cap, "%s/%s", H.cwd, path);
    return 0;
}

static int child_of(int parent, const char* name) {
    host_node_t* p = &H.nodes[parent];
    for (int i = 0; i < p->child_count; i++) {
        int c = p->children[i];
        if (!strcmp(H.nodes[c].name, name)) return c;
    }
    return -1;
}

static int resolve_abs(const char* path) {
    if (!strcmp(path, "/")) return 0;
    char work[256];
    snprintf(work, sizeof(work), "%s", path);
    int at = 0;
    for (char* part = strtok(work, "/"); part; part = strtok(0, "/")) {
        if (!strcmp(part, ".")) continue;
        if (!strcmp(part, "..")) {
            if (H.nodes[at].parent >= 0) at = H.nodes[at].parent;
            continue;
        }
        at = child_of(at, part);
        if (at < 0) return -1;
    }
    return at;
}

static int resolve_path(const char* path) {
    char full[256];
    if (abs_path(path, full, sizeof(full)) < 0) return -1;
    return resolve_abs(full);
}

static int resolve_parent(const char* path, char* leaf, size_t leaf_cap) {
    char full[256], parent[256];
    if (abs_path(path, full, sizeof(full)) < 0) return -1;
    char* slash = strrchr(full, '/');
    if (!slash || !slash[1]) return -1;
    snprintf(leaf, leaf_cap, "%s", slash + 1);
    if (slash == full) strcpy(parent, "/");
    else {
        *slash = 0;
        snprintf(parent, sizeof(parent), "%s", full);
    }
    return resolve_abs(parent);
}

static int under_appdata(int idx) {
    while (idx >= 0) {
        if (idx == H.appdata_node || idx == H.private_node) return 1;
        idx = H.nodes[idx].parent;
    }
    return 0;
}

static int fd_alloc(void) {
    for (int i = 3; i < MAX_FDS; i++) if (!H.fds[i].used) {
        memset(&H.fds[i], 0, sizeof(H.fds[i]));
        H.fds[i].used = 1;
        H.fds[i].node = -1; H.fds[i].pipe = -1; H.fds[i].sock = -1;
        return i;
    }
    return -1;
}

static void fd_release(int fd) {
    if (fd < 3 || fd >= MAX_FDS || !H.fds[fd].used) return;
    host_fd_t* f = &H.fds[fd];
    if (f->type == FD_PIPE && f->pipe >= 0) {
        host_pipe_t* p = &H.pipes[f->pipe];
        if (f->pipe_write) p->writers--; else p->readers--;
        if (!p->readers && !p->writers) p->used = 0;
    }
    if (f->type == FD_SOCKET && f->sock >= 0) memset(&H.socks[f->sock], 0, sizeof(H.socks[0]));
    memset(f, 0, sizeof(*f));
}

static int node_write(host_node_t* n, uint32_t offset, const void* buf, uint32_t len) {
    if ((uint64_t)offset + len > 16 * 1024 * 1024) return host_neg(GK_ERR_NOSPC);
    if (offset + len > n->capacity) {
        uint32_t cap = n->capacity ? n->capacity : 256;
        while (cap < offset + len) cap *= 2;
        uint8_t* data = (uint8_t*)realloc(n->data, cap);
        if (!data) return host_neg(GK_ERR_NOMEM);
        memset(data + n->capacity, 0, cap - n->capacity);
        n->data = data; n->capacity = cap;
    }
    memcpy(n->data + offset, buf, len);
    if (offset + len > n->size) n->size = offset + len;
    return (int)len;
}

static void fill_stat(int idx, void* out) {
    uint32_t st[3];
    host_node_t* n = &H.nodes[idx];
    st[0] = (n->type == NODE_DIR ? 0x4000u : 0x8000u) | 0666u;
    st[1] = n->size;
    st[2] = (uint32_t)idx;
    memcpy(out, st, sizeof(st));
}

static int sock_alloc(void) {
    for (int i = 0; i < MAX_SOCKS; i++) if (!H.socks[i].used) {
        memset(&H.socks[i], 0, sizeof(H.socks[i]));
        H.socks[i].used = 1;
        return i;
    }
    return -1;
}

void gk_host_net_set_connect_result(int32_t result) { ensure_init(); H.connect_result = result; }

int gk_host_net_feed(int32_t fd, const void* data, uint32_t len) {
    ensure_init();
    if (fd < 0 || fd >= MAX_FDS || H.fds[fd].type != FD_SOCKET) return 0;
    host_sock_t* s = &H.socks[H.fds[fd].sock];
    if (len > sizeof(s->rx) - s->rx_len) len = sizeof(s->rx) - s->rx_len;
    memcpy(s->rx + s->rx_len, data, len);
    s->rx_len += len;
    return (int)len;
}

uint32_t gk_host_net_last_send_len(void) { return H.last_send_len; }
uint32_t gk_host_net_last_send(const void** data) {
    if (data) *data = H.last_send;
    return H.last_send_len;
}

static void note_send(const void* buf, uint32_t len) {
    H.last_send_len = len > sizeof(H.last_send) ? sizeof(H.last_send) : len;
    memcpy(H.last_send, buf, H.last_send_len);
}

static uint32_t gui_dispatch(uint32_t num, uint32_t a1, uint32_t a2,
                             uint32_t a3, uint32_t a4, uint32_t a5) {
    if (num == GK_SYS_GUI_WIN_CREATE) {
        uint32_t outer_w = (uint16_t)(a3 >> 16), outer_h = (uint16_t)a3;
        const char* title = (const char*)gk_host_ptr(a4);
        if (!title || outer_w < GK_WIN_MIN_OUTER_WIDTH || outer_h < GK_WIN_MIN_OUTER_HEIGHT ||
            outer_w > 1024 || outer_h > 768)
            return 0;
        for (int i = 0; i < MAX_WINDOWS; i++) if (!H.windows[i].used) {
            host_window_t* w = &H.windows[i];
            uint32_t content_w = outer_w - 2u * GK_WIN_BORDER_THICKNESS;
            uint32_t content_h = outer_h - GK_WIN_TITLE_BAR_HEIGHT - 2u * GK_WIN_BORDER_THICKNESS;
            w->pixels = (uint32_t*)calloc((size_t)content_w * content_h, 4);
            if (!w->pixels) return 0;
            w->used = 1; w->x = (int)a1; w->y = (int)a2;
            if ((uint32_t)w->x >= 1024) w->x = 0;
            if ((uint32_t)w->y >= 768) w->y = 0;
            w->outer_width = outer_w; w->outer_height = outer_h;
            w->width = content_w; w->height = content_h;
            snprintf(w->title, sizeof(w->title), "%s", title);
            return (uint32_t)i + 1;
        }
        return 0;
    }
    host_window_t* w = window_from_handle(a1);
    if (!w) return host_neg(GK_ERR_INVAL);
    uint32_t width = (uint16_t)(a4 >> 16), height = (uint16_t)a4;
    if (num == GK_SYS_GUI_FILL_RECT) {
        int x0 = (int)a2 < 0 ? 0 : (int)a2, y0 = (int)a3 < 0 ? 0 : (int)a3;
        int x1 = (int)a2 + (int)width, y1 = (int)a3 + (int)height;
        if (x1 > (int)w->width) x1 = (int)w->width;
        if (y1 > (int)w->height) y1 = (int)w->height;
        for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) w->pixels[y * w->width + x] = a5;
        return 0;
    }
    if (num == GK_SYS_GUI_DRAW_STRING) return a4 ? 0 : host_neg(GK_ERR_FAULT);
    if (num == GK_SYS_GUI_SET_PIXEL) {
        if (a2 < w->width && a3 < w->height) w->pixels[a3 * w->width + a2] = a5;
        return 0;
    }
    if (num == GK_SYS_GUI_BLIT || num == GK_SYS_GUI_READ) {
        if (!width || !height || !a5 ||
            (uint64_t)width * height > GK_GUI_MAX_BLIT_PIXELS)
            return host_neg(GK_ERR_FAULT);
        uint32_t* user = (uint32_t*)gk_host_ptr(a5);
        int dx = (int)a2, dy = (int)a3;
        for (uint32_t row = 0; row < height; row++) {
            int yy = dy + (int)row;
            if (yy < 0 || yy >= (int)w->height) continue;
            int sx = 0, xx = dx, count = (int)width;
            if (xx < 0) { sx = -xx; count += xx; xx = 0; }
            if (xx + count > (int)w->width) count = (int)w->width - xx;
            if (count <= 0) continue;
            if (num == GK_SYS_GUI_BLIT)
                memcpy(w->pixels + yy * w->width + xx, user + row * width + sx, (size_t)count * 4);
            else
                memcpy(user + row * width + sx, w->pixels + yy * w->width + xx, (size_t)count * 4);
        }
        return 0;
    }
    if (num == GK_SYS_GUI_SET_TITLE) {
        snprintf(w->title, sizeof(w->title), "%s", (const char*)gk_host_ptr(a2));
        return 0;
    }
    if (num == GK_SYS_GUI_WIN_STATE) {
        if (a2 == 3) {
            w->x = (int16_t)(a3 & 0xffff); w->y = (int16_t)(a3 >> 16);
            uint32_t nw = (uint16_t)(a4 >> 16), nh = (uint16_t)a4;
            if (nw && nh && (nw != w->outer_width || nh != w->outer_height) &&
                nw >= GK_WIN_MIN_OUTER_WIDTH && nh >= GK_WIN_MIN_OUTER_HEIGHT &&
                nw <= 1024 && nh <= 768) {
                uint32_t content_w = nw - 2u * GK_WIN_BORDER_THICKNESS;
                uint32_t content_h = nh - GK_WIN_TITLE_BAR_HEIGHT - 2u * GK_WIN_BORDER_THICKNESS;
                uint32_t* p = (uint32_t*)calloc((size_t)content_w * content_h, 4);
                if (!p) return host_neg(GK_ERR_NOMEM);
                free(w->pixels); w->pixels = p;
                w->outer_width = nw; w->outer_height = nh;
                w->width = content_w; w->height = content_h;
            }
        }
        return a2 <= 4 ? 0 : host_neg(GK_ERR_INVAL);
    }
    return host_neg(GK_ERR_NOSYS);
}

static uint32_t file_dispatch(uint32_t num, uint32_t a1, uint32_t a2,
                              uint32_t a3, uint32_t a4, uint32_t a5) {
    (void)a4; (void)a5;
    if (num == GK_SYS_OPEN) {
        const char* path = (const char*)gk_host_ptr(a1);
        uint32_t flags = a2;
        int idx = resolve_path(path);
        int write_intent = (flags & 3u) != GK_OPEN_READ || (flags & (GK_OPEN_CREATE | GK_OPEN_TRUNC | GK_OPEN_APPEND));
        if (idx < 0 && (flags & GK_OPEN_CREATE)) {
            char leaf[64];
            int parent = resolve_parent(path, leaf, sizeof(leaf));
            if (parent < 0 || !under_appdata(parent)) return host_neg(GK_ERR_ACCES);
            idx = node_new(leaf, NODE_FILE, parent);
            if (idx < 0) return host_neg(GK_ERR_NOSPC);
        }
        if (idx < 0) return host_neg(GK_ERR_NOENT);
        if (write_intent && !under_appdata(idx)) return host_neg(GK_ERR_ACCES);
        if ((flags & GK_OPEN_TRUNC) && H.nodes[idx].type == NODE_FILE) H.nodes[idx].size = 0;
        int fd = fd_alloc();
        if (fd < 0) return host_neg(GK_ERR_MFILE);
        H.fds[fd].type = FD_FILE; H.fds[fd].node = idx;
        H.fds[fd].append = (flags & GK_OPEN_APPEND) != 0;
        if (H.fds[fd].append) H.fds[fd].offset = H.nodes[idx].size;
        return (uint32_t)fd;
    }
    if (num == GK_SYS_CLOSE) { fd_release((int)a1); return 0; }
    if (num == GK_SYS_ISATTY) return a1 < 3 ? 1 : 0;
    if (num == GK_SYS_READ || num == GK_SYS_WRITE) {
        if (a1 >= MAX_FDS || !H.fds[a1].used) return host_neg(GK_ERR_BADF);
        host_fd_t* f = &H.fds[a1];
        void* buf = (void*)gk_host_ptr(a2);
        if (f->type == FD_CONSOLE) return num == GK_SYS_WRITE ? a3 : 0;
        if (f->type == FD_PIPE) {
            host_pipe_t* p = &H.pipes[f->pipe];
            if (num == GK_SYS_WRITE) {
                if (!f->pipe_write) return host_neg(GK_ERR_BADF);
                uint32_t space = PIPE_SIZE - p->count;
                uint32_t n = a3 < space ? a3 : space;
                for (uint32_t i = 0; i < n; i++) p->data[(p->start + p->count + i) % PIPE_SIZE] = ((uint8_t*)buf)[i];
                p->count += n;
                return n ? n : host_neg(GK_ERR_AGAIN);
            }
            if (f->pipe_write) return host_neg(GK_ERR_BADF);
            if (!p->count) return p->writers ? host_neg(GK_ERR_AGAIN) : 0;
            uint32_t n = a3 < p->count ? a3 : p->count;
            for (uint32_t i = 0; i < n; i++) ((uint8_t*)buf)[i] = p->data[(p->start + i) % PIPE_SIZE];
            p->start = (p->start + n) % PIPE_SIZE; p->count -= n;
            return n;
        }
        if (f->type != FD_FILE) return host_neg(GK_ERR_BADF);
        host_node_t* n = &H.nodes[f->node];
        if (num == GK_SYS_READ) {
            if (f->offset >= n->size) return 0;
            uint32_t len = a3;
            if (len > n->size - f->offset) len = n->size - f->offset;
            memcpy(buf, n->data + f->offset, len);
            f->offset += len;
            return len;
        }
        if (!under_appdata(f->node)) return host_neg(GK_ERR_ACCES);
        if (f->append) f->offset = n->size;
        int r = node_write(n, f->offset, buf, a3);
        if (r > 0) f->offset += (uint32_t)r;
        return (uint32_t)r;
    }
    if (num == GK_SYS_LSEEK) {
        if (a1 >= MAX_FDS || H.fds[a1].type != FD_FILE) return host_neg(GK_ERR_BADF);
        host_fd_t* f = &H.fds[a1];
        int32_t base = a3 == GK_SEEK_SET ? 0 : a3 == GK_SEEK_CUR ? (int32_t)f->offset : (int32_t)H.nodes[f->node].size;
        int32_t next = base + (int32_t)a2;
        if (next < 0) return host_neg(GK_ERR_INVAL);
        f->offset = (uint32_t)next;
        return f->offset;
    }
    if (num == GK_SYS_STAT || num == GK_SYS_FSTAT) {
        int idx = num == GK_SYS_STAT ? resolve_path((const char*)gk_host_ptr(a1)) :
            (a1 < MAX_FDS && H.fds[a1].type == FD_FILE ? H.fds[a1].node : -1);
        if (idx < 0) return host_neg(num == GK_SYS_STAT ? GK_ERR_NOENT : GK_ERR_BADF);
        fill_stat(idx, (void*)gk_host_ptr(a2));
        return 0;
    }
    return host_neg(GK_ERR_NOSYS);
}

static int remove_from_parent(int idx) {
    int p = H.nodes[idx].parent;
    if (p < 0) return -1;
    host_node_t* parent = &H.nodes[p];
    for (int i = 0; i < parent->child_count; i++) if (parent->children[i] == idx) {
        memmove(parent->children + i, parent->children + i + 1,
                (size_t)(parent->child_count - i - 1) * sizeof(int));
        parent->child_count--;
        return 0;
    }
    return -1;
}

static uint32_t file_dispatch2(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3) {
    if (num == GK_SYS_PIPE) {
        int pi = -1;
        for (int i = 0; i < MAX_PIPES; i++) if (!H.pipes[i].used) { pi = i; break; }
        if (pi < 0) return host_neg(GK_ERR_MFILE);
        int r = fd_alloc(), w = fd_alloc();
        if (r < 0 || w < 0) return host_neg(GK_ERR_MFILE);
        memset(&H.pipes[pi], 0, sizeof(H.pipes[pi]));
        H.pipes[pi].used = 1; H.pipes[pi].readers = 1; H.pipes[pi].writers = 1;
        H.fds[r].type = FD_PIPE; H.fds[r].pipe = pi; H.fds[r].pipe_write = 0;
        H.fds[w].type = FD_PIPE; H.fds[w].pipe = pi; H.fds[w].pipe_write = 1;
        ((int32_t*)gk_host_ptr(a1))[0] = r; ((int32_t*)gk_host_ptr(a1))[1] = w;
        return 0;
    }
    if (num == GK_SYS_DUP2) {
        if (a1 >= MAX_FDS || !H.fds[a1].used) return host_neg(GK_ERR_BADF);
        if (a2 != 0xFFFFFFFFu && a2 >= MAX_FDS) return host_neg(GK_ERR_BADF);
        if (a2 == a1) return a1;
        host_fd_t copy = H.fds[a1];
        int nfd = -1;
        if (a2 == 0xFFFFFFFFu) {
            for (int i = 3; i < MAX_FDS; i++) if (!H.fds[i].used) { nfd = i; break; }
            if (nfd < 0) return host_neg(GK_ERR_MFILE);
        } else {
            nfd = (int)a2;
            fd_release(nfd);
        }
        H.fds[nfd] = copy;
        H.fds[nfd].used = 1;
        if (copy.type == FD_PIPE) {
            if (copy.pipe_write) H.pipes[copy.pipe].writers++;
            else H.pipes[copy.pipe].readers++;
        }
        return (uint32_t)nfd;
    }
    if (num == GK_SYS_FTRUNCATE || num == GK_SYS_TRUNCATE) {
        int idx;
        uint32_t len = a2;
        if (num == GK_SYS_FTRUNCATE) {
            if (a1 >= MAX_FDS || H.fds[a1].type != FD_FILE) return host_neg(GK_ERR_BADF);
            idx = H.fds[a1].node;
        } else {
            idx = resolve_path((const char*)gk_host_ptr(a1));
            if (idx < 0) return host_neg(GK_ERR_NOENT);
        }
        host_node_t* n = &H.nodes[idx];
        if (n->type != NODE_FILE) return host_neg(GK_ERR_ISDIR);
        if (!under_appdata(idx)) return host_neg(GK_ERR_ACCES);
        if (len > n->capacity) {
            uint8_t zero = 0;
            while (n->size < len) if (node_write(n, n->size, &zero, 1) < 0) return host_neg(GK_ERR_NOSPC);
        }
        n->size = len;
        return 0;
    }
    if (num == GK_SYS_MKDIR) {
        char leaf[64];
        if (resolve_path((const char*)gk_host_ptr(a1)) >= 0) return host_neg(GK_ERR_EXIST);
        int parent = resolve_parent((const char*)gk_host_ptr(a1), leaf, sizeof(leaf));
        if (parent < 0 || !under_appdata(parent)) return host_neg(GK_ERR_ACCES);
        return node_new(leaf, NODE_DIR, parent) >= 0 ? 0 : host_neg(GK_ERR_NOSPC);
    }
    if (num == GK_SYS_UNLINK || num == GK_SYS_RMDIR) {
        int idx = resolve_path((const char*)gk_host_ptr(a1));
        if (idx <= 0) return host_neg(GK_ERR_NOENT);
        if (!under_appdata(idx)) return host_neg(GK_ERR_ACCES);
        if (num == GK_SYS_UNLINK && H.nodes[idx].type != NODE_FILE) return host_neg(GK_ERR_ISDIR);
        if (num == GK_SYS_RMDIR && (H.nodes[idx].type != NODE_DIR || H.nodes[idx].child_count)) return host_neg(GK_ERR_NOTEMPTY);
        remove_from_parent(idx);
        node_clear(&H.nodes[idx]);
        return 0;
    }
    if (num == GK_SYS_RENAME) {
        int idx = resolve_path((const char*)gk_host_ptr(a1));
        if (idx <= 0) return host_neg(GK_ERR_NOENT);
        if (!under_appdata(idx)) return host_neg(GK_ERR_ACCES);
        char leaf[64];
        int parent = resolve_parent((const char*)gk_host_ptr(a2), leaf, sizeof(leaf));
        if (parent < 0 || !under_appdata(parent)) return host_neg(GK_ERR_ACCES);
        int dst = child_of(parent, leaf);
        if (dst >= 0) {
            if (H.nodes[dst].type == NODE_DIR && H.nodes[dst].child_count) return host_neg(GK_ERR_NOTEMPTY);
            remove_from_parent(dst); node_clear(&H.nodes[dst]);
        }
        remove_from_parent(idx);
        host_node_t* n = &H.nodes[idx];
        snprintf(n->name, sizeof(n->name), "%s", leaf);
        n->parent = parent;
        host_node_t* p = &H.nodes[parent];
        if (p->child_count >= MAX_CHILDREN) return host_neg(GK_ERR_NOSPC);
        p->children[p->child_count++] = idx;
        return 0;
    }
    if (num == GK_SYS_GETDENTS) {
        if (a1 >= MAX_FDS || H.fds[a1].type != FD_FILE) return host_neg(GK_ERR_BADF);
        host_fd_t* f = &H.fds[a1];
        int idx = f->node;
        if (H.nodes[idx].type != NODE_DIR) return host_neg(GK_ERR_NOTDIR);
        uint32_t written = 0;
        while (f->offset < (uint32_t)H.nodes[idx].child_count) {
            int c = H.nodes[idx].children[f->offset];
            uint32_t nl = (uint32_t)strlen(H.nodes[c].name);
            uint32_t reclen = (4 + 2 + 1 + nl + 1 + 3) & ~3u;
            if (written + reclen > a3) break;
            uint8_t rec[80]; memset(rec, 0, sizeof(rec));
            *(uint32_t*)rec = (uint32_t)c;
            *(uint16_t*)(rec + 4) = (uint16_t)reclen;
            rec[6] = H.nodes[c].type == NODE_DIR ? GK_DT_DIR : GK_DT_REG;
            memcpy(rec + 7, H.nodes[c].name, nl + 1);
            memcpy((uint8_t*)gk_host_ptr(a2) + written, rec, reclen);
            written += reclen; f->offset++;
        }
        return written;
    }
    if (num == GK_SYS_GETCWD) {
        uint32_t len = (uint32_t)strlen(H.cwd) + 1;
        if (len > a2) return host_neg(GK_ERR_RANGE);
        memcpy((void*)gk_host_ptr(a1), H.cwd, len);
        return a1;
    }
    if (num == GK_SYS_CHDIR) {
        int idx = resolve_path((const char*)gk_host_ptr(a1));
        if (idx < 0 || H.nodes[idx].type != NODE_DIR) return host_neg(GK_ERR_NOENT);
        if (idx == 0) strcpy(H.cwd, "/"); else {
            const char* path = (const char*)gk_host_ptr(a1);
            abs_path(path, H.cwd, sizeof(H.cwd));
        }
        return 0;
    }
    if (num == GK_SYS_PRIVATE_DIR) {
        static const char path[] = "/APPPRIVATE/0123456789ABCDEF0123456789ABCDEF";
        if (a2 < sizeof(path)) return host_neg(GK_ERR_RANGE);
        memcpy((void*)gk_host_ptr(a1), path, sizeof(path));
        return 0;
    }
    return host_neg(GK_ERR_NOSYS);
}

static uint32_t sock_dispatch(uint32_t num, uint32_t a1, uint32_t a2,
                              uint32_t a3, uint32_t a4) {
    if (num == GK_SYS_SOCK_SOCKET) {
        if (a1 != 2) return host_neg(GK_ERR_INVAL);
        int si = sock_alloc();
        int fd = fd_alloc();
        if (si < 0 || fd < 0) return host_neg(GK_ERR_MFILE);
        H.socks[si].type = (int)a2;
        H.fds[fd].type = FD_SOCKET; H.fds[fd].sock = si;
        return (uint32_t)fd;
    }
    if (num == GK_SYS_SOCK_DNS) {
        *(uint32_t*)gk_host_ptr(a2) = 0x7f000001u;
        return 0;
    }
    if (a1 >= MAX_FDS || H.fds[a1].type != FD_SOCKET) return host_neg(GK_ERR_NOTSOCK);
    host_sock_t* s = &H.socks[H.fds[a1].sock];
    if (num == GK_SYS_SOCK_CONNECT) {
        if (H.connect_result == 0) s->connected = 1;
        return (uint32_t)H.connect_result;
    }
    if (num == GK_SYS_SOCK_SEND || num == GK_SYS_SOCK_SENDTO) {
        if (s->type == 1 && !s->connected) return host_neg(GK_ERR_NOTCONN);
        note_send((const void*)gk_host_ptr(a2), a3);
        return a3;
    }
    if (num == GK_SYS_SOCK_RECV || num == GK_SYS_SOCK_RECVFROM) {
        if (!s->rx_len) return host_neg(GK_ERR_AGAIN);
        uint32_t n = a3 < s->rx_len ? a3 : s->rx_len;
        memcpy((void*)gk_host_ptr(a2), s->rx, n);
        memmove(s->rx, s->rx + n, s->rx_len - n);
        s->rx_len -= n;
        if (num == GK_SYS_SOCK_RECVFROM && a4) {
            uint8_t sa[16] = {2,0,0,0,127,0,0,1};
            memcpy((void*)gk_host_ptr(a4), sa, 16);
        }
        return n;
    }
    if (num == GK_SYS_SOCK_BIND) { s->bound = 1; return 0; }
    if (num == GK_SYS_SOCK_LISTEN) { s->listening = 1; return 0; }
    if (num == GK_SYS_SOCK_ACCEPT) return host_neg(GK_ERR_AGAIN);
    if (num == GK_SYS_SOCK_GETNAME) {
        uint8_t sa[16] = {2,0,0,0,127,0,0,1};
        memcpy((void*)gk_host_ptr(a3), sa, 16);
        return 0;
    }
    if (num == GK_SYS_SOCK_SHUTDOWN) { s->connected = 0; return 0; }
    if (num == GK_SYS_SOCK_SELECT) {
        uint32_t ready = 0;
        if (a2 && s->rx_len) { *(uint32_t*)gk_host_ptr(a2) = 1u << a1; ready++; }
        if (a3) { *(uint32_t*)gk_host_ptr(a3) = 1u << a1; ready++; }
        return ready;
    }
    if (num == GK_SYS_SOCK_TLS_CONNECT) return s->connected ? 0 : host_neg(GK_ERR_NOTCONN);
    return host_neg(GK_ERR_NOSYS);
}

static uint32_t dispatch(uint32_t num, uint32_t a1, uint32_t a2,
                         uint32_t a3, uint32_t a4, uint32_t a5) {
    ensure_init();
    if (num == GK_SYS_ABI_VERSION) return GEMINI_ABI_VERSION;
    if (num == GK_SYS_CAPABILITIES) {
        if (a1 == 0) return GK_CAP_GUI_CORE | GK_CAP_GUI_BLIT | GK_CAP_GUI_READBACK |
            GK_CAP_GUI_WINDOW_STATE | GK_CAP_FILE_IO | GK_CAP_FILE_METADATA |
            GK_CAP_PRIVATE_STORAGE | GK_CAP_NET_TCP_CLIENT | GK_CAP_NET_TCP_SERVER |
            GK_CAP_NET_UDP | GK_CAP_NET_TLS | GK_CAP_PROCESS_SPAWN |
            GK_CAP_PROCESS_THREADS | GK_CAP_DEBUG | GK_CAP_RTC |
            GK_CAP_INPUT_MOUSE_EXTENDED | GK_CAP_AUDIO_BEEP | GK_CAP_PROCESS_LIST |
            GK_CAP_FILE_TRUNCATE | GK_CAP_SHELL_PIPES;
        if (a1 == 1) return 0;
        return host_neg(GK_ERR_INVAL);
    }
    if (num == GK_SYS_GET_TICKS) return H.ticks;
    if (num == GK_SYS_PROCESS_SLEEP) { H.ticks += a1; return 0; }
    if (num == GK_SYS_PROCESS_YIELD) return 0;
    if (num == GK_SYS_GETPID) return 1234;
    if (num == GK_SYS_INPUT_POLL) {
        host_window_t* w = window_from_handle(a1);
        if (!w || !a2) return host_neg(GK_ERR_INVAL);
        if (w->event_tail == w->event_head) return 0;
        memcpy((void*)gk_host_ptr(a2), &w->events[w->event_tail], sizeof(host_event_t));
        w->event_tail = (w->event_tail + 1) % MAX_EVENTS;
        return 1;
    }
    if (num >= GK_SYS_GUI_FILL_RECT && num <= GK_SYS_GUI_WIN_CREATE)
        return gui_dispatch(num, a1, a2, a3, a4, a5);
    if (num == GK_SYS_GUI_BLIT || num == GK_SYS_GUI_READ || num == GK_SYS_GUI_SET_TITLE || num == GK_SYS_GUI_WIN_STATE)
        return gui_dispatch(num, a1, a2, a3, a4, a5);
    if ((num >= GK_SYS_WRITE && num <= GK_SYS_CHDIR) || num == GK_SYS_PIPE ||
        num == GK_SYS_DUP2 || num == GK_SYS_PRIVATE_DIR || num == GK_SYS_RENAME ||
        num == GK_SYS_FTRUNCATE || num == GK_SYS_TRUNCATE || num == GK_SYS_UNLINK ||
        num == GK_SYS_MKDIR || num == GK_SYS_RMDIR || num == GK_SYS_GETDENTS) {
        uint32_t r = file_dispatch(num, a1, a2, a3, a4, a5);
        if ((int32_t)r != -GK_ERR_NOSYS) return r;
        return file_dispatch2(num, a1, a2, a3);
    }
    if (num >= GK_SYS_SOCK_SOCKET && num <= GK_SYS_SOCK_TLS_CONNECT)
        return sock_dispatch(num, a1, a2, a3, a4);
    if (num == GK_SYS_SPEAKER_BEEP || num == GK_SYS_STDIN_RELEASE) return 0;
    if (num == GK_SYS_RTC_TIME) {
        uint16_t year = 2025;
        uint8_t fields[6] = {1, 1, 0, 0, 0, 0};
        uint32_t epoch = 1735689600u;
        memcpy((void*)gk_host_ptr(a1), &year, 2);
        memcpy((uint8_t*)gk_host_ptr(a1) + 2, fields, 6);
        memcpy((uint8_t*)gk_host_ptr(a1) + 8, &epoch, 4);
        return 0;
    }
    if (num == GK_SYS_TIMES) {
        uint32_t tms[4] = {H.ticks, 0, 0, 0};
        if (a1) memcpy((void*)gk_host_ptr(a1), tms, sizeof(tms));
        return H.ticks;
    }
    if (num == GK_SYS_GETTIMEOFDAY) {
        uint32_t tv[2] = {1735689600u, (H.ticks % 18u) * 55555u};
        memcpy((void*)gk_host_ptr(a1), tv, sizeof(tv));
        return 0;
    }
    if (num == GK_SYS_FORK || num == GK_SYS_EXECVE || num == GK_SYS_THREAD_CREATE) return host_neg(GK_ERR_NOSYS);
    if (num == GK_SYS_WAIT) return host_neg(GK_ERR_CHILD);
    if (num == GK_SYS_SPAWN || num == GK_SYS_SPAWN2 || num == GK_SYS_SPAWN3) return host_neg(GK_ERR_NOSYS);
    if (num == GK_SYS_PROC_LIST) {
        struct { uint32_t pid; uint8_t state, user, pad[2]; char name[32]; } row;
        memset(&row, 0, sizeof(row)); row.pid = 1234; row.user = 1;
        snprintf(row.name, sizeof(row.name), "hosttest");
        if (a2) memcpy((void*)gk_host_ptr(a1), &row, sizeof(row));
        return a2 ? 1 : 0;
    }
    if (num == GK_SYS_ISATTY) return a1 < 3 ? 1 : 0;
    if (num == GK_SYS_SIGACTION) {
        if (!a1 || a1 >= 32 || a1 == GK_SIGKILL || a1 == GK_SIGSTOP) return host_neg(GK_ERR_INVAL);
        if (a3) memcpy(gk_host_ptr(a3), &H.sig_handlers[a1], 4);
        H.sig_handlers[a1] = a2;
        return 0;
    }
    if (num == GK_SYS_SIGPROCMASK) {
        if (a3) memcpy(gk_host_ptr(a3), &H.sig_mask, 4);
        if (a2) {
            uint32_t set;
            memcpy(&set, gk_host_ptr(a2), 4);
            if (a1 == GK_SIG_BLOCK) H.sig_mask |= set;
            else if (a1 == GK_SIG_UNBLOCK) H.sig_mask &= ~set;
            else if (a1 == GK_SIG_SETMASK) H.sig_mask = set;
            else return host_neg(GK_ERR_INVAL);
        }
        return 0;
    }
    if (num == GK_SYS_ALARM) { H.alarm_deadline = a1 ? H.ticks + a1 * 18u : 0; return 0; }
    if (num == GK_SYS_PAUSE) return host_neg(GK_ERR_INTR);
    if (num == GK_SYS_TCGETATTR) {
        if (a1 >= 3) return host_neg(GK_ERR_NOTTY);
        memcpy(gk_host_ptr(a2), &H.tty_lflag, 4);
        return 0;
    }
    if (num == GK_SYS_TCSETATTR) {
        if (a1 >= 3) return host_neg(GK_ERR_NOTTY);
        memcpy(&H.tty_lflag, gk_host_ptr(a3), 4);
        H.tty_lflag &= GK_TTY_ISIG | GK_TTY_ICANON | GK_TTY_ECHO;
        return 0;
    }
    if (num == GK_SYS_APPGET) {
        if (a1 == 2 || a1 == 5) return 0;
        if (a1 == 1 || a1 == 6) return host_neg(GK_ERR_NOSYS);
        if (a1 == 3) {
            snprintf(H.app_repo, sizeof(H.app_repo), "%s", (const char*)gk_host_ptr(a2));
            return 0;
        }
        if (a1 == 4) {
            uint32_t len = (uint32_t)strlen(H.app_repo) + 1;
            if (len > a3) len = a3;
            memcpy(gk_host_ptr(a2), H.app_repo, len);
            return 0;
        }
        return host_neg(GK_ERR_INVAL);
    }
    return host_neg(GK_ERR_NOSYS);
}

uint32_t gk_host_syscall0(uint32_t num) {
    return gk_host_syscall5(num, 0, 0, 0, 0, 0);
}

uint32_t gk_host_syscall5(uint32_t num, uint32_t a1, uint32_t a2,
                          uint32_t a3, uint32_t a4, uint32_t a5) {
    uint32_t result = dispatch(num, a1, a2, a3, a4, a5);
    if (trace_len < TRACE_MAX) {
        gk_host_syscall_t* t = &trace_log[trace_len++];
        t->number = num; t->a1 = a1; t->a2 = a2; t->a3 = a3; t->a4 = a4; t->a5 = a5;
        t->result = (int32_t)result;
    }
    return result;
}
