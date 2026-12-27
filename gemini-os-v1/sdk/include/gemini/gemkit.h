#ifndef GEMINI_GEMKIT_H
#define GEMINI_GEMKIT_H

// gemkit.h - Gemini OS SDK 1.3 syscall surface.
//
// Thin, header-only C wrappers over the int 0x80 syscall ABI.
// Link nothing; include and go. Syscall numbers and ABI constants are
// generated into abi.h from sdk/abi/gemini-abi.json.
//
// GEMKIT_HOST: when defined, syscalls route to gk_host_syscall*() so SDK
// programs can be compiled and conformance-tested on the host.

#include <stdint.h>
#include "abi.h"
#include "errors.h"

#ifdef GEMKIT_HOST
#include "hostmock.h"
#define gk_syscall0(n) gk_host_syscall0(n)
#define gk_syscall5(n,a,b,c,d,e) gk_host_syscall5(n,a,b,c,d,e)
#else
// ---- int 0x80 syscall glue ----
// ABI: eax=number, ebx/ecx/edx/esi/edi = args 1..5, return in eax.
// The memory clobber is mandatory: syscalls can write user memory and may
// context-switch before returning.
static inline uint32_t gk_syscall0(uint32_t num) {
    uint32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num) : "memory");
    return ret;
}
static inline uint32_t gk_syscall5(uint32_t num, uint32_t a1, uint32_t a2,
                                   uint32_t a3, uint32_t a4, uint32_t a5) {
    uint32_t ret;
    __asm__ volatile("int $0x80"
        : "=a"(ret)
        : "a"(num), "b"(a1), "c"(a2), "d"(a3), "S"(a4), "D"(a5)
        : "memory");
    return ret;
}
#endif

#ifdef GEMKIT_HOST
#define GK_PTR32(ptr) gk_host_ptr32((const void*)(ptr))
#else
#define GK_PTR32(ptr) ((uint32_t)(uintptr_t)(ptr))
#endif

// One- and two-argument convenience forms used by higher-level headers.
// They remain the same five-register hardware ABI with unused registers zeroed.
static inline uint32_t gk_syscall1(uint32_t num, uint32_t a1) {
    return gk_syscall5(num, a1, 0, 0, 0, 0);
}

static inline uint32_t gk_syscall2(uint32_t num, uint32_t a1, uint32_t a2) {
    return gk_syscall5(num, a1, a2, 0, 0, 0);
}

// Window handles are opaque kernel values. Historically the SDK exposes them
// as void*, so keep that representation for source compatibility.
typedef void* gk_win_t;
typedef gk_win_t gk_window_t;

// Event payload layout is the kernel app_event_t layout.
// d0/d1/d2 meaning depends on type:
//   KEY:         d0 = character
//   MOUSE_CLICK: d0 = x, d1 = y, d2 = button (content-relative)
//   RESIZE:      d0 = content width, d1 = content height
//   MOUSE_DOWN/UP/MOVE/DBLCLK: d0 = x, d1 = y, d2 = button/buttons
typedef struct {
    uint32_t type;
    uint32_t d0, d1, d2;
} gk_event_t;

// Keyboard constants
#define GK_KEY_BACKSPACE 8
#define GK_KEY_ENTER     13
#define GK_KEY_ESC       27

// Window state operations for gk_win_state(). These compatibility names
// alias the generated GK_WIN_* constants in abi.h.
#define GK_WIN_STATE_MINIMIZE GK_WIN_MINIMIZE
#define GK_WIN_STATE_MAXIMIZE GK_WIN_MAXIMIZE
#define GK_WIN_STATE_RESTORE  GK_WIN_RESTORE
#define GK_WIN_STATE_GEOMETRY GK_WIN_SET_GEOMETRY
#define GK_WIN_STATE_HIDE     GK_WIN_HIDE

static inline uint32_t gk_ticks(void) {
    return gk_syscall0(GK_SYS_GET_TICKS);
}

// SYS_PROCESS_SLEEP consumes native timer ticks. The kernel PIT is the
// legacy 18.2 Hz clock, so gk_sleep_ms performs the historical conversion.
static inline void gk_sleep_ticks(uint32_t ticks) {
    gk_syscall1(GK_SYS_PROCESS_SLEEP, ticks);
}

static inline void gk_sleep_ms(uint32_t ms) {
    uint32_t ticks = (ms / 1000u) * 18u + ((ms % 1000u) * 18u) / 1000u;
    gk_sleep_ticks(ticks ? ticks : 1u);
}

static inline void gk_sleep(uint32_t ms) {
    gk_sleep_ms(ms);
}

static inline void gk_exit(int32_t code) {
    gk_syscall1(GK_SYS_PROCESS_EXIT, (uint32_t)code);
    for (;;) { }
}

static inline void gk_puts(const char* s) {
    uint32_t len = 0;
    while (s[len]) len++;
    gk_syscall5(GK_SYS_WRITE, 1, GK_PTR32(s), len, 0, 0);
}

// Create a window at screen position x,y. For kernel compatibility, width
// and height are the OUTER window dimensions. The drawable content surface is
// smaller: width - 2*GK_WIN_BORDER_THICKNESS by
// height - GK_WIN_TITLE_BAR_HEIGHT - 2*GK_WIN_BORDER_THICKNESS.
// All drawing coordinates and resize-event dimensions are content-relative.
// Returns NULL on failure. New windows start focused and visible.
static inline gk_win_t gk_win_create(int x, int y, int width, int height, const char* title) {
    return (gk_win_t)(uintptr_t)gk_syscall5(GK_SYS_GUI_WIN_CREATE,
        (uint32_t)x, (uint32_t)y,
        (((uint32_t)width & 0xFFFFu) << 16) | ((uint32_t)height & 0xFFFFu),
        GK_PTR32(title), 0);
}

// Preferred content-sized constructor: width/height describe the drawable
// surface and the border/title-bar allowance is added here. The legacy
// gk_win_create() outer-size behavior is intentionally left unchanged.
static inline gk_win_t gk_win_create_content(int x, int y, int width, int height,
                                             const char* title) {
    int min_w = (int)GK_WIN_MIN_OUTER_WIDTH - (int)(2u * GK_WIN_BORDER_THICKNESS);
    int min_h = (int)GK_WIN_MIN_OUTER_HEIGHT - (int)GK_WIN_TITLE_BAR_HEIGHT -
                (int)(2u * GK_WIN_BORDER_THICKNESS);
    if (width < min_w || height < min_h ||
        width > 65535 - (int)(2u * GK_WIN_BORDER_THICKNESS) ||
        height > 65535 - (int)GK_WIN_TITLE_BAR_HEIGHT - (int)(2u * GK_WIN_BORDER_THICKNESS))
        return (gk_win_t)0;
    return gk_win_create(x, y,
        width + (int)(2u * GK_WIN_BORDER_THICKNESS),
        height + (int)GK_WIN_TITLE_BAR_HEIGHT + (int)(2u * GK_WIN_BORDER_THICKNESS),
        title);
}

static inline int32_t gk_fill_rect(gk_win_t win, int x, int y,
                                   int width, int height, uint32_t color) {
    return (int32_t)gk_syscall5(GK_SYS_GUI_FILL_RECT,
        (uint32_t)(uintptr_t)win, (uint32_t)x, (uint32_t)y,
        (((uint32_t)width & 0xFFFFu) << 16) | ((uint32_t)height & 0xFFFFu),
        color);
}

static inline int32_t gk_draw_string(gk_win_t win, int x, int y,
                                     const char* text, uint32_t color) {
    return (int32_t)gk_syscall5(GK_SYS_GUI_DRAW_STRING,
        (uint32_t)(uintptr_t)win, (uint32_t)x, (uint32_t)y,
        GK_PTR32(text), color);
}

// The kernel historically takes the pixel color in the fifth register.
static inline int32_t gk_set_pixel(gk_win_t win, int x, int y, uint32_t color) {
    return (int32_t)gk_syscall5(GK_SYS_GUI_SET_PIXEL,
        (uint32_t)(uintptr_t)win, (uint32_t)x, (uint32_t)y, 0, color);
}

// Returns 1 when an event was filled, 0 when none is pending, negative on error.
static inline int32_t gk_poll_event(gk_win_t win, gk_event_t* ev) {
    return (int32_t)gk_syscall2(GK_SYS_INPUT_POLL,
        (uint32_t)(uintptr_t)win, GK_PTR32(ev));
}

// Bulk pixel upload: pixels must be tightly packed 32-bit ARGB in row-major
// order, width*height elements. Width and height are 16-bit ABI fields, and
// width*height must not exceed GK_GUI_MAX_BLIT_PIXELS. This is the fast path
// for canvases and games.
static inline int32_t gk_blit(gk_win_t win, int x, int y,
                              uint32_t width, uint32_t height, const uint32_t* pixels) {
    return (int32_t)gk_syscall5(GK_SYS_GUI_BLIT,
        (uint32_t)(uintptr_t)win, (uint32_t)x, (uint32_t)y,
        ((width & 0xFFFFu) << 16) | (height & 0xFFFFu),
        GK_PTR32(pixels));
}

// Bulk pixel readback in the same tightly packed ARGB format, with the same
// dimension and GK_GUI_MAX_BLIT_PIXELS limits as gk_blit.
static inline int32_t gk_read_pixels(gk_win_t win, int x, int y,
                                     uint32_t width, uint32_t height, uint32_t* pixels) {
    return (int32_t)gk_syscall5(GK_SYS_GUI_READ,
        (uint32_t)(uintptr_t)win, (uint32_t)x, (uint32_t)y,
        ((width & 0xFFFFu) << 16) | (height & 0xFFFFu),
        GK_PTR32(pixels));
}

static inline int32_t gk_win_set_title(gk_win_t win, const char* title) {
    return (int32_t)gk_syscall5(GK_SYS_GUI_SET_TITLE,
        (uint32_t)(uintptr_t)win, GK_PTR32(title), 0, 0, 0);
}

static inline int32_t gk_win_state(gk_win_t win, uint32_t operation) {
    return (int32_t)gk_syscall5(GK_SYS_GUI_WIN_STATE,
        (uint32_t)(uintptr_t)win, operation, 0, 0, 0);
}

static inline int32_t gk_win_minimize(gk_win_t win) {
    return gk_win_state(win, GK_WIN_STATE_MINIMIZE);
}

static inline int32_t gk_win_maximize(gk_win_t win) {
    return gk_win_state(win, GK_WIN_STATE_MAXIMIZE);
}

static inline int32_t gk_win_restore(gk_win_t win) {
    return gk_win_state(win, GK_WIN_STATE_RESTORE);
}

static inline int32_t gk_win_hide(gk_win_t win) {
    return gk_win_state(win, GK_WIN_STATE_HIDE);
}

// Set outer window geometry. width/height use the same kernel-compatible
// outer-dimension convention as gk_win_create().
static inline int32_t gk_win_set_geometry(gk_win_t win, int32_t x, int32_t y,
                                          uint32_t width, uint32_t height) {
    uint32_t xy = (((uint32_t)(uint16_t)y) << 16) | (uint32_t)(uint16_t)x;
    uint32_t wh = ((width & 0xFFFFu) << 16) | (height & 0xFFFFu);
    return (int32_t)gk_syscall5(GK_SYS_GUI_WIN_STATE,
        (uint32_t)(uintptr_t)win, GK_WIN_STATE_GEOMETRY, xy, wh, 0);
}

// Set position and drawable content size; the border/title-bar allowance is
// added before issuing the kernel geometry operation.
static inline int32_t gk_win_set_content_geometry(gk_win_t win, int32_t x, int32_t y,
                                                  uint32_t width, uint32_t height) {
    if (width > 65535u - 2u * GK_WIN_BORDER_THICKNESS ||
        height > 65535u - GK_WIN_TITLE_BAR_HEIGHT - 2u * GK_WIN_BORDER_THICKNESS)
        return -GK_ERR_INVAL;
    return gk_win_set_geometry(win, x, y,
        width + 2u * GK_WIN_BORDER_THICKNESS,
        height + GK_WIN_TITLE_BAR_HEIGHT + 2u * GK_WIN_BORDER_THICKNESS);
}

// Start a tone (Hz) or stop it (freq == 0). Non-blocking.
static inline int32_t gk_beep(uint32_t freq_hz) {
    return (int32_t)gk_syscall1(GK_SYS_SPEAKER_BEEP, freq_hz);
}

static inline int32_t gk_beep_stop(void) {
    return gk_beep(0);
}

#endif
