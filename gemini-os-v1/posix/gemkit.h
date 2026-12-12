// gemkit.h - Gemini OS kit for POSIX apps: windows, pixels, input, speaker.
// Self-contained static-inline syscall wrappers (int 0x80 ABI); no libc
// dependency beyond stdint. Safe to include from any posix/ app or runtime
// port. Define GEMKIT_HOST before including to get no-op stubs for host-side
// smoke-test builds (they compile but never touch hardware).
#ifndef GEMKIT_H
#define GEMKIT_H

#include <stdint.h>

#define GK_SYS_GET_TICKS         0
#define GK_SYS_GUI_FILL_RECT     3
#define GK_SYS_GUI_DRAW_STRING   4
#define GK_SYS_GUI_SET_PIXEL     5
#define GK_SYS_GUI_WIN_CREATE    6
#define GK_SYS_PROCESS_SLEEP     11
#define GK_SYS_INPUT_POLL        16
#define GK_SYS_GUI_BLIT          79
#define GK_SYS_SPEAKER_BEEP      81

#ifdef GEMKIT_HOST

static inline uint32_t gk_syscall0(uint32_t n) { (void)n; return 0; }
static inline uint32_t gk_syscall5(uint32_t n, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) {
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return n == GK_SYS_GUI_WIN_CREATE ? 1u : 0u;   // fake a valid window handle
}
static inline uint32_t gk_syscall2(uint32_t n, uint32_t a, uint32_t b) {
    (void)n; (void)a; (void)b; return 0;
}
static inline uint32_t gk_syscall1(uint32_t n, uint32_t a) { (void)n; (void)a; return 0; }

#else

// "memory" clobber is mandatory: int 0x80 can write user memory (INPUT_POLL)
// and may context-switch before returning.
static inline uint32_t gk_syscall0(uint32_t num) {
    uint32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num) : "memory");
    return ret;
}
static inline uint32_t gk_syscall1(uint32_t num, uint32_t a) {
    uint32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a) : "memory");
    return ret;
}
static inline uint32_t gk_syscall2(uint32_t num, uint32_t a, uint32_t b) {
    uint32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a), "c"(b) : "memory");
    return ret;
}
static inline uint32_t gk_syscall5(uint32_t num, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) {
    uint32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e) : "memory");
    return ret;
}

#endif

// ---- Events (mirror kernel app_event_t) ----
typedef struct {
    uint32_t type;
    uint32_t d0, d1, d2;
} gk_event_t;

#define GK_EVT_NONE        0
#define GK_EVT_KEY         1   // d0 = character
#define GK_EVT_MOUSE_CLICK 2   // d0 = x, d1 = y (content-relative), d2 = button
#define GK_EVT_RESIZE      3   // d0 = content width, d1 = content height

typedef void* gk_win_t;

// Create a window; NULL on failure. New windows start focused and visible.
static inline gk_win_t gk_win_create(int x, int y, int w, int h, const char* title) {
    return (gk_win_t)(uintptr_t)gk_syscall5(GK_SYS_GUI_WIN_CREATE,
                                 (uint32_t)x, (uint32_t)y,
                                 (((uint32_t)w << 16) | (uint32_t)h),
                                 (uint32_t)(uintptr_t)title, 0);
}
static inline void gk_fill_rect(gk_win_t win, int x, int y, int w, int h, uint32_t color) {
    gk_syscall5(GK_SYS_GUI_FILL_RECT, (uint32_t)(uintptr_t)win, (uint32_t)x, (uint32_t)y,
                (((uint32_t)w << 16) | (uint32_t)h), color);
}
static inline void gk_draw_string(gk_win_t win, int x, int y, const char* s, uint32_t color) {
    gk_syscall5(GK_SYS_GUI_DRAW_STRING, (uint32_t)(uintptr_t)win, (uint32_t)x, (uint32_t)y,
                (uint32_t)(uintptr_t)s, color);
}
static inline void gk_set_pixel(gk_win_t win, int x, int y, uint32_t color) {
    gk_syscall5(GK_SYS_GUI_SET_PIXEL, (uint32_t)(uintptr_t)win, (uint32_t)x, (uint32_t)y, 0, color);
}
// 1 event pending (filled), 0 none, -1 error.
static inline int gk_poll_event(gk_win_t win, gk_event_t* ev) {
    return (int)gk_syscall2(GK_SYS_INPUT_POLL, (uint32_t)(uintptr_t)win, (uint32_t)(uintptr_t)ev);
}

// Start a tone (Hz) or stop it (freq == 0). Non-blocking.
static inline void gk_beep(uint32_t freq) {
    gk_syscall1(GK_SYS_SPEAKER_BEEP, freq);
}

// PIT runs at ~18.2Hz; sleep at least one tick.
static inline void gk_sleep_ms(uint32_t ms) {
    uint32_t ticks = (ms * 18u) / 1000u;
    gk_syscall1(GK_SYS_PROCESS_SLEEP, ticks ? ticks : 1u);
}
static inline uint32_t gk_ticks(void) {
    return gk_syscall0(GK_SYS_GET_TICKS);
}

#endif
