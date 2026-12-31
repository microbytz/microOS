#ifndef GEMINI_TRUETYPE_H
#define GEMINI_TRUETYPE_H

#include <stddef.h>
#include <stdint.h>
#include "canvas.h"

// Optional scalable TrueType text rendering for canvases. This module is
// separate from the allocation-free bitmap canvas core: small rasterized
// glyphs are retained in a bounded process-global cache, and oversized glyph
// bitmaps allocate temporary memory through the process allocator.
//
// SECURITY/TRUST CONTRACT: the bundled parser is stb_truetype v1.26, which
// explicitly does not bounds-check every offset in malformed font data. Only
// pass fonts trusted by the application. Do not use this API for untrusted
// downloaded or user-supplied font files. The data_size argument is only a
// basic validity check; it does not bound the parser's reads.
//
// The caller owns the font bytes and must keep them alive and unmodified
// while the initialized font handle is in use. The handle itself is value storage and
// needs no destroy call.

#define GK_TTF_STORAGE_WORDS 48u
#define GK_TTF_MAX_PIXEL_HEIGHT 512.0f

typedef struct {
    uintptr_t opaque[GK_TTF_STORAGE_WORDS];
} gk_ttf_font_t;

// Initialize the first font in a TTF file. Returns 0 or a negative GK_ERR_*.
int32_t gk_ttf_init(gk_ttf_font_t* font, const void* data, size_t data_size);

// Initialize a font by index. Index 0 is the normal single-font case; later
// indexes are for trusted TrueType collections.
int32_t gk_ttf_init_index(gk_ttf_font_t* font, const void* data,
                          size_t data_size, uint32_t font_index);

// Clear the process-global glyph cache and release its cached bitmaps. The
// cache is bounded to 64 glyph bitmaps of at most 4096 coverage bytes each
// (at most 256 KiB in total) and is shared by initialized fonts. Cache entry
// access is internally synchronized; applications remain subject to the
// runtime's normal allocator and threading rules. Clearing is optional;
// applications never need to destroy font handles for cache bookkeeping.
void gk_ttf_cache_clear(void);

// Return the scaled typographic line advance in whole pixels, rounded up.
int32_t gk_ttf_line_height(const gk_ttf_font_t* font, float pixel_height,
                           uint32_t* line_height);

// Measure the maximum horizontal advance of explicit-length UTF-8 text in
// whole pixels, rounded up. Newlines reset the advance; carriage returns are
// ignored; tabs advance by four spaces. No complex shaping is performed.
int32_t gk_ttf_measure_text_utf8(const gk_ttf_font_t* font,
                                 float pixel_height,
                                 const char* text, size_t text_length,
                                 uint32_t* width);

// Draw explicit-length UTF-8 text with a scalable TrueType font. x,y are the
// top-left corner of the first typographic line box (not the baseline).
// color_argb is alpha-blended over the canvas. Input is Unicode-cmap mapped;
// common decomposed Latin accents are composed. There is no bidirectional
// text, complex-script shaping, ligature formation, emoji presentation, or
// font fallback chain. Missing glyphs use U+FFFD, then '?', then .notdef.
int32_t gk_canvas_draw_ttf_text_utf8(gk_canvas_t* canvas,
                                     const gk_ttf_font_t* font,
                                     int32_t x, int32_t y,
                                     float pixel_height,
                                     const char* text, size_t text_length,
                                     uint32_t color_argb);

// NUL-terminated convenience wrapper.
static inline int32_t gk_canvas_draw_ttf_text(gk_canvas_t* canvas,
                                              const gk_ttf_font_t* font,
                                              int32_t x, int32_t y,
                                              float pixel_height,
                                              const char* text,
                                              uint32_t color_argb) {
    size_t length = 0;
    if (!text) return gk_error_result(GK_ERR_INVAL);
    while (text[length]) length++;
    return gk_canvas_draw_ttf_text_utf8(canvas, font, x, y, pixel_height,
                                        text, length, color_argb);
}

#endif
