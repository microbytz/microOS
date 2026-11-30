// Gemini OS Application SDK
// Public syscall ABI for ring-3 apps. Self-contained: no kernel headers needed.
#ifndef GEMINI_APP_H
#define GEMINI_APP_H

#include <stdint.h>

// ---- Syscall numbers (must match kernel syscall.h) ----
#define SYS_GET_TICKS            0
#define SYS_PMM_ALLOC            1
#define SYS_PMM_FREE             2
#define SYS_GUI_FILL_RECT        3
#define SYS_GUI_DRAW_STRING      4
#define SYS_GUI_SET_PIXEL        5
#define SYS_GUI_WIN_CREATE       6
#define SYS_FS_READ              7
#define SYS_FS_LIST              8
#define SYS_FS_CREATE            9
#define SYS_PROCESS_YIELD        10
#define SYS_PROCESS_SLEEP        11
#define SYS_PROCESS_EXIT         12
#define SYS_PROCESS_CREATE       13
#define SYS_PROCESS_CREATE_USER  14
#define SYS_MEM_ALLOC            15
#define SYS_INPUT_POLL           16
#define SYS_FS_OPEN              17
#define SYS_FS_WRITE             18
#define SYS_FS_SIZE              19
#define SYS_FS_DELETE            20
#define SYS_RTC_TIME             21

// ---- Raw syscall wrappers ----
// NOTE: every wrapper needs the "memory" clobber — int 0x80 can write to
// caller-visible memory (e.g. SYS_INPUT_POLL's event struct) and may switch
// context to another process before returning.
static inline uint32_t syscall0(uint32_t num) {
    uint32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num) : "memory");
    return ret;
}
static inline uint32_t syscall1(uint32_t num, uint32_t a) {
    uint32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a) : "memory");
    return ret;
}
static inline uint32_t syscall2(uint32_t num, uint32_t a, uint32_t b) {
    uint32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a), "c"(b) : "memory");
    return ret;
}
static inline uint32_t syscall3(uint32_t num, uint32_t a, uint32_t b, uint32_t c) {
    uint32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a), "c"(b), "d"(c) : "memory");
    return ret;
}
static inline uint32_t syscall4(uint32_t num, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    uint32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a), "c"(b), "d"(c), "S"(d) : "memory");
    return ret;
}
static inline uint32_t syscall5(uint32_t num, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) {
    uint32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e) : "memory");
    return ret;
}

// ---- Process API ----
static inline uint32_t sys_ticks(void)            { return syscall0(SYS_GET_TICKS); }
static inline void     sys_yield(void)            { syscall0(SYS_PROCESS_YIELD); }
static inline void     sys_sleep(uint32_t ticks)  { syscall1(SYS_PROCESS_SLEEP, ticks); }
static inline void     sys_exit(int code)         { syscall1(SYS_PROCESS_EXIT, (uint32_t)code); for (;;) {} }

// ---- GUI API ----
// A "window handle" is an opaque pointer to the kernel's window_t.
typedef void* win_t;

// create a window; returns NULL on failure
static inline win_t win_create(int x, int y, int w, int h, const char* title) {
    return (win_t)syscall5(SYS_GUI_WIN_CREATE,
                           (uint32_t)x, (uint32_t)y,
                           (((uint32_t)w << 16) | (uint32_t)h),
                           (uint32_t)title, 0);
}
static inline void win_fill_rect(win_t win, int x, int y, int w, int h, uint32_t color) {
    syscall5(SYS_GUI_FILL_RECT, (uint32_t)win, (uint32_t)x, (uint32_t)y,
             (((uint32_t)w << 16) | (uint32_t)h), color);
}
static inline void win_draw_string(win_t win, int x, int y, const char* s, uint32_t color) {
    syscall5(SYS_GUI_DRAW_STRING, (uint32_t)win, (uint32_t)x, (uint32_t)y,
             (uint32_t)s, color);
}
static inline void win_set_pixel(win_t win, int x, int y, uint32_t color) {
    syscall5(SYS_GUI_SET_PIXEL, (uint32_t)win, (uint32_t)x, (uint32_t)y, 0, color);
}

// ---- Input events ----
typedef struct {
    uint32_t type;
    uint32_t d0, d1, d2;
} app_event_t;

#define APP_EVT_NONE        0
#define APP_EVT_KEY         1   // d0 = character
#define APP_EVT_MOUSE_CLICK 2   // d0 = x, d1 = y (content-relative), d2 = button
#define APP_EVT_RESIZE      3   // d0 = content width, d1 = content height

// Returns 1 if an event was received, 0 if none pending, -1 on error.
static inline int poll_event(win_t win, app_event_t* ev) {
    return (int)syscall2(SYS_INPUT_POLL, (uint32_t)win, (uint32_t)ev);
}

// ---- Heap ----
// Raw page allocator: returns zeroed memory, page-granular. NULL on failure.
static inline void* mem_alloc(uint32_t bytes) {
    return (void*)syscall1(SYS_MEM_ALLOC, bytes);
}

// Small first-fit free-list malloc built on mem_alloc.
typedef struct __app_heap_blk {
    uint32_t size;              // payload bytes
    uint32_t free;
    struct __app_heap_blk* next;
} __app_heap_blk_t;

static __app_heap_blk_t* __app_heap_head = 0;

#define APP_HEAP_GRAB 16384     // bytes per mem_alloc call

static void* app_malloc(uint32_t n) {
    if (n == 0) return 0;
    n = (n + 7u) & ~7u;         // 8-byte align payloads
    for (__app_heap_blk_t* b = __app_heap_head; b; b = b->next) {
        if (b->free && b->size >= n) {
            // split if enough room for another block
            if (b->size >= n + (uint32_t)sizeof(__app_heap_blk_t) + 8) {
                __app_heap_blk_t* nb = (__app_heap_blk_t*)((uint8_t*)(b + 1) + n);
                nb->size = b->size - n - (uint32_t)sizeof(__app_heap_blk_t);
                nb->free = 1;
                nb->next = b->next;
                b->next = nb;
                b->size = n;
            }
            b->free = 0;
            return (void*)(b + 1);
        }
    }
    uint32_t want = n + (uint32_t)sizeof(__app_heap_blk_t);
    if (want < APP_HEAP_GRAB) want = APP_HEAP_GRAB;
    uint8_t* region = (uint8_t*)mem_alloc(want);
    if (!region) return 0;
    __app_heap_blk_t* b = (__app_heap_blk_t*)region;
    b->size = want - (uint32_t)sizeof(__app_heap_blk_t);
    b->free = 1;
    b->next = 0;
    if (!__app_heap_head) __app_heap_head = b;
    else { __app_heap_blk_t* t = __app_heap_head; while (t->next) t = t->next; t->next = b; }
    return app_malloc(n);
}

static void app_free(void* p) {
    if (!p) return;
    __app_heap_blk_t* b = ((__app_heap_blk_t*)p) - 1;
    b->free = 1;
    // coalesce with following free blocks
    __app_heap_blk_t* nx = b->next;
    if (nx && nx->free) {
        b->size += (uint32_t)sizeof(__app_heap_blk_t) + nx->size;
        b->next = nx->next;
    }
}

// ---- Filesystem ----
// Handle is an opaque kernel pointer (an fs_node). Paths are '/'-separated
// from root, case-insensitive: "/APPS/FOO.TXT" or "APPS/FOO.TXT".
typedef void* fd_t;

// Open a file or directory by path. create!=0 creates a missing file of
// init_size bytes. Returns NULL on failure.
static inline fd_t fs_open(const char* path, int create, uint32_t init_size) {
    return (fd_t)syscall3(SYS_FS_OPEN, (uint32_t)path, (uint32_t)create, init_size);
}
// Bytes read (0 at EOF/error).
static inline int fs_read(fd_t fd, void* buf, uint32_t len, uint32_t offset) {
    return (int)syscall4(SYS_FS_READ, (uint32_t)fd, (uint32_t)buf, len, offset);
}
// Bytes written; grows the file when writing past its current size.
static inline int fs_write(fd_t fd, const void* buf, uint32_t len, uint32_t offset) {
    return (int)syscall4(SYS_FS_WRITE, (uint32_t)fd, (uint32_t)buf, len, offset);
}
static inline int fs_size(fd_t fd) {
    return (int)syscall1(SYS_FS_SIZE, (uint32_t)fd);
}
static inline int fs_delete(fd_t fd) {
    return (int)syscall1(SYS_FS_DELETE, (uint32_t)fd);
}
// List a directory (fd opened on a dir path) into buf as "NAME\nNAME\n".
static inline int fs_list(fd_t dirfd, char* buf, uint32_t size) {
    return (int)syscall3(SYS_FS_LIST, (uint32_t)dirfd, (uint32_t)buf, size);
}

// ---- Real-time clock ----
// Wall-clock snapshot; epoch = seconds since 1970-01-01 UTC.
typedef struct {
    uint16_t year;
    uint8_t  month, day, hour, minute, second, _pad;
    uint32_t epoch;
} rtc_time_t;

static inline int rtc_read(rtc_time_t* out) {
    return (int)syscall1(SYS_RTC_TIME, (uint32_t)out);
}

// ---- Small string helpers (no libc) ----
static int app_strlen(const char* s) { int n = 0; while (s[n]) n++; return n; }
static void app_strcpy(char* d, const char* s) { while ((*d++ = *s++)) {} }
static int app_strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
static int app_strncmp(const char* a, const char* b, int n) {
    for (int i = 0; i < n; i++) {
        if (a[i] != b[i] || !a[i]) return (unsigned char)a[i] - (unsigned char)b[i];
    }
    return 0;
}
// itoa into a caller buffer (unsigned). Returns end of written string.
static char* app_u32_to_str(uint32_t v, char* buf) {
    char tmp[10]; int n = 0;
    if (!v) { buf[0] = '0'; buf[1] = 0; return buf + 1; }
    while (v) { tmp[n++] = '0' + (v % 10); v /= 10; }
    while (n) *buf++ = tmp[--n];
    *buf = 0;
    return buf;
}
static int app_atoi(const char* s) {
    int v = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return v;
}
// epoch seconds -> civil date (Hinnant's civil-from-days; integer math).
static void rtc_epoch_to_date(uint32_t epoch, uint16_t* y, uint8_t* m, uint8_t* d) {
    uint32_t z = epoch / 86400u + 719468u;
    uint32_t era = z / 146097u;
    uint32_t doe = z - era * 146097u;
    uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    uint32_t yy = yoe + era * 400u;
    uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    uint32_t mp = (5u * doy + 2u) / 153u;
    *d = (uint8_t)(doy - (153u * mp + 2u) / 5u + 1u);
    *m = (uint8_t)(mp + (mp < 10 ? 3 : -9));
    *y = (uint16_t)(yy + (*m <= 2));
}

// ---- Text console helpers ----
// Scrollable line buffer rendered into a window — gives CLI-style apps a
// text-mode surface without reimplementing scroll/render each time.
#define APP_TB_LINES  48
#define APP_TB_W      96
typedef struct {
    char lines[APP_TB_LINES][APP_TB_W];
    int count;
    int scroll;     // index of first visible line (<= count)
} app_textbuf_t;

static void tb_init(app_textbuf_t* tb) { tb->count = 0; tb->scroll = 0; }

static void tb_add(app_textbuf_t* tb, const char* s) {
    if (tb->count == APP_TB_LINES) {
        // Drop the oldest line, shift up
        for (int i = 0; i < APP_TB_LINES - 1; i++)
            app_strcpy(tb->lines[i], tb->lines[i + 1]);
        tb->count--;
        if (tb->scroll > 0) tb->scroll--;
    }
    int i = 0;
    while (s[i] && i < APP_TB_W - 1) { tb->lines[tb->count][i] = s[i]; i++; }
    tb->lines[tb->count][i] = 0;
    tb->count++;
    // Auto-scroll to the newest line unless the user scrolled up
    if (tb->scroll == tb->count - 1) tb->scroll = tb->count;
}

// Render visible lines into win at (x,y), rows lines high (10px line pitch).
static void tb_render(app_textbuf_t* tb, win_t win, int x, int y,
                      int rows, uint32_t color) {
    int first = tb->scroll;
    if (first > tb->count - rows) first = tb->count - rows;
    if (first < 0) first = 0;
    for (int r = 0; r < rows; r++) {
        int li = first + r;
        if (li >= tb->count) break;
        win_draw_string(win, x, y + r * 10, tb->lines[li], color);
    }
}

static void tb_scroll_up(app_textbuf_t* tb, int rows) {
    if (tb->scroll - rows < 0) tb->scroll = 0; else tb->scroll -= rows;
}
static void tb_scroll_down(app_textbuf_t* tb, int rows) {
    tb->scroll += rows;
    if (tb->scroll > tb->count) tb->scroll = tb->count;
}

// Line editor: feed key chars; returns 1 when Enter produces a finished line.
#define APP_RDLINE_MAX 96
typedef struct {
    char buf[APP_RDLINE_MAX];
    int len;
} app_readline_t;

static void rl_init(app_readline_t* rl) { rl->len = 0; rl->buf[0] = 0; }

// Feed one APP_EVT_KEY char (d0). Returns 1 on Enter (rl->buf holds the line
// and the editor resets), else 0.
static int rl_key(app_readline_t* rl, uint32_t ch) {
    if (ch == '\n' || ch == '\r') {
        rl->buf[rl->len] = 0;
        return rl->len > 0;
    }
    if (ch == '\b') {
        if (rl->len > 0) rl->buf[--rl->len] = 0;
        return 0;
    }
    if (ch >= ' ' && ch < 0x7F && rl->len < APP_RDLINE_MAX - 1) {
        rl->buf[rl->len++] = (char)ch;
        rl->buf[rl->len] = 0;
    }
    return 0;
}

#endif
