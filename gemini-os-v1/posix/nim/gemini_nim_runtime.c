/* GCC emulated TLS for single-threaded Nim programs on Gemini.
 * Each process has one instance per TLS descriptor. Do not use with threads.
 */
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "gemini_nim_compat.h"
#include "../gemkit.h"

/* Whole-file loader for gemini.nim readFileBytes. Returns the number of
 * bytes read (truncated at capacity), or a negative value on error. The
 * trailing byte count never exceeds capacity. */
int gemnim_read_file(const char *path, unsigned char *buf, unsigned int capacity) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    unsigned int total = 0;
    while (total < capacity) {
        unsigned n = fread(buf + total, 1, capacity - total, f);
        if (!n) break;
        total += n;
    }
    fclose(f);
    return (int)total;
}

long long ftello(FILE *file) {
    return ftell(file);
}

int fseeko(FILE *file, long long offset, int whence) {
    if (offset < -2147483647LL - 1 || offset > 2147483647LL) return -1;
    return fseek(file, (int)offset, whence);
}

struct emutls_control {
    size_t size, align;
    union { size_t offset; void *ptr; } location;
    void *initial;
};

void *__emutls_get_address(struct emutls_control *control) {
    if (!control->location.ptr) {
        size_t align = control->align;
        if (align < sizeof(void *)) align = sizeof(void *);
        void *raw = malloc(control->size + align - 1);
        if (!raw) abort();
        size_t address = ((size_t)raw + align - 1) & ~(align - 1);
        void *ptr = (void *)address;
        if (control->initial) memcpy(ptr, control->initial, control->size);
        else memset(ptr, 0, control->size);
        control->location.ptr = ptr;
    }
    return control->location.ptr;
}

/* Gemini GUI shim used by posix/nim/gemini.nim. Keeping the int 0x80 calls in
 * this small C runtime avoids depending on Nim backend inline-asm details. */
int32_t gemnim_win_create(int32_t x, int32_t y, uint32_t width, uint32_t height,
                          const char* title) {
    return (int32_t)(uintptr_t)gk_win_create((int)x, (int)y, (int)width, (int)height, title);
}
int32_t gemnim_win_create_content(int32_t x, int32_t y, uint32_t width, uint32_t height,
                                  const char* title) {
    return (int32_t)(uintptr_t)gk_win_create_content((int)x, (int)y, (int)width, (int)height, title);
}
int32_t gemnim_fill_rect(uint32_t win, int32_t x, int32_t y,
                         uint32_t width, uint32_t height, uint32_t color) {
    return gk_fill_rect((gk_win_t)(uintptr_t)win, (int)x, (int)y, width, height, color);
}
int32_t gemnim_draw_string(uint32_t win, int32_t x, int32_t y,
                           const char* text, uint32_t color) {
    return gk_draw_string((gk_win_t)(uintptr_t)win, (int)x, (int)y, text, color);
}
int32_t gemnim_set_pixel(uint32_t win, int32_t x, int32_t y, uint32_t color) {
    return gk_set_pixel((gk_win_t)(uintptr_t)win, (int)x, (int)y, color);
}
int32_t gemnim_blit(uint32_t win, int32_t x, int32_t y,
                    uint32_t width, uint32_t height, const uint32_t* pixels) {
    return gk_blit((gk_win_t)(uintptr_t)win, (int)x, (int)y, width, height, pixels);
}
int32_t gemnim_read_pixels(uint32_t win, int32_t x, int32_t y,
                           uint32_t width, uint32_t height, uint32_t* pixels) {
    return gk_read_pixels((gk_win_t)(uintptr_t)win, (int)x, (int)y, width, height, pixels);
}
int32_t gemnim_poll_event(uint32_t win, void* event) {
    return gk_poll_event((gk_win_t)(uintptr_t)win, (gk_event_t*)event);
}
int32_t gemnim_set_title(uint32_t win, const char* title) {
    return gk_win_set_title((gk_win_t)(uintptr_t)win, title);
}
int32_t gemnim_win_set_geometry(uint32_t win, int32_t x, int32_t y,
                                uint32_t width, uint32_t height) {
    return gk_win_set_geometry((gk_win_t)(uintptr_t)win, x, y, width, height);
}
int32_t gemnim_win_set_content_geometry(uint32_t win, int32_t x, int32_t y,
                                        uint32_t width, uint32_t height) {
    return gk_win_set_content_geometry((gk_win_t)(uintptr_t)win, x, y, width, height);
}
int32_t gemnim_win_state(uint32_t win, uint32_t operation) {
    return gk_win_state((gk_win_t)(uintptr_t)win, operation);
}
uint32_t gemnim_ticks(void) { return gk_ticks(); }
void gemnim_sleep_ms(uint32_t ms) { gk_sleep_ms(ms); }
int32_t gemnim_beep(uint32_t freq_hz) { return gk_beep(freq_hz); }
