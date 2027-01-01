#ifndef GEMINI_TRUETYPE_H
#define GEMINI_TRUETYPE_H

#include <stddef.h>
#include <stdint.h>
#include "canvas.h"

// Optional scalable TrueType text rendering for canvases. This module is
// separate from the allocation-free bitmap canvas core: shaping and measuring
// allocate bounded temporary layout arrays, small rasterized glyphs are
// retained in a bounded process-global cache, and oversized glyph bitmaps
// allocate temporary memory through the process allocator.
//
// SECURITY/TRUST CONTRACT: the bundled parser is stb_truetype v1.26, which
// explicitly does not bounds-check every offset in malformed font data. The
// fast gk_ttf_init/gk_ttf_init_index paths are only for fonts trusted by the
// application. For downloaded or user-supplied fonts, use
// gk_ttf_init_checked/gk_ttf_init_index_checked or gk_ttf_validate. Checked
// initialization rejects fonts outside the validated glyf subset and disables
// unvalidated kern/GPOS/SVG readers, but it is still a defensive parser subset
// rather than a complete formal guarantee.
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
// This fast path retains the trusted-font contract above.
int32_t gk_ttf_init(gk_ttf_font_t* font, const void* data, size_t data_size);

// Initialize a font by index. Index 0 is the normal single-font case; later
// indexes are for trusted TrueType collections.
int32_t gk_ttf_init_index(gk_ttf_font_t* font, const void* data,
                          size_t data_size, uint32_t font_index);

// Validate a glyf-based TrueType font without invoking the trusted parser.
// Validation bounds the table directory, required tables, cmap, loca/glyf
// outline structure, compound-glyph references and recursion depth. It is a
// defensive subset rather than a proof that every semantic font rule is
// correct. CFF/OpenType outlines, variable fonts and color fonts are outside
// the checked subset.
int32_t gk_ttf_validate(const void* data, size_t data_size,
                        uint32_t font_index);

// Checked initialization for downloaded or user-supplied fonts. It performs
// gk_ttf_validate before parser initialization and disables stb_truetype's
// unvalidated kern/GPOS/SVG table readers. OpenType GSUB tables used by the
// layout code are still parsed with explicit bounds checks. Kerning in kern
// or GPOS tables is therefore not used by checked fonts.
int32_t gk_ttf_init_checked(gk_ttf_font_t* font, const void* data,
                            size_t data_size);
int32_t gk_ttf_init_index_checked(gk_ttf_font_t* font, const void* data,
                                  size_t data_size, uint32_t font_index);

// Clear the process-global glyph and shaped-layout caches. The glyph cache is
// bounded to 64 bitmaps of at most 4096 coverage bytes each (at most 256 KiB
// in total) and is shared by initialized fonts; up to four shaped layouts of
// at most 1024 input bytes are also retained. Cache access is internally
// synchronized; applications remain subject to the runtime's normal allocator
// and threading rules. Clearing is optional; applications never need to
// destroy font handles for cache bookkeeping.
void gk_ttf_cache_clear(void);

// Return the scaled typographic line advance in whole pixels, rounded up.
int32_t gk_ttf_line_height(const gk_ttf_font_t* font, float pixel_height,
                           uint32_t* line_height);

// Measure the maximum horizontal advance of explicit-length UTF-8 text in
// whole pixels, rounded up. Newlines reset the advance; carriage returns are
// ignored; tabs advance by four spaces. The layout engine performs common
// Latin ligature substitution, limited Arabic joining-form substitution and
// simplified bidirectional reordering. This is still not a full Unicode
// shaping engine.
int32_t gk_ttf_measure_text_utf8(const gk_ttf_font_t* font,
                                 float pixel_height,
                                 const char* text, size_t text_length,
                                 uint32_t* width);

// Chain variants use the first font with a cmap glyph for each codepoint.
// fonts is a contiguous array of initialized handles; font_count is 1..16.
// Metrics and line breaking use the first font. The fallback chain supports
// monochrome glyphs from later fonts (including monochrome emoji fonts), but
// color font formats are not rendered.
int32_t gk_ttf_measure_text_chain_utf8(const gk_ttf_font_t* fonts,
                                       uint32_t font_count,
                                       float pixel_height,
                                       const char* text, size_t text_length,
                                       uint32_t* width);

// Draw explicit-length UTF-8 text with a scalable TrueType font. x,y are the
// top-left corner of the first typographic line box (not the baseline).
// color_argb is alpha-blended over the canvas. Input is Unicode-cmap mapped;
// common decomposed Latin accents are composed. Latin ligatures, limited
// Arabic joining forms and simplified bidirectional reordering are applied.
// Zero-width combining marks are horizontally centered over the preceding
// base glyph as a fallback. Missing glyphs use U+FFFD, then '?', then
// .notdef. Complex scripts other than basic Arabic, full Unicode bidi control
// processing, GPOS/anchor mark positioning, vertical mark stacking, color
// emoji and hinting-aware output remain outside the implementation.
int32_t gk_canvas_draw_ttf_text_utf8(gk_canvas_t* canvas,
                                     const gk_ttf_font_t* font,
                                     int32_t x, int32_t y,
                                     float pixel_height,
                                     const char* text, size_t text_length,
                                     uint32_t color_argb);

// Font-chain variant; see gk_ttf_measure_text_chain_utf8.
int32_t gk_canvas_draw_ttf_text_chain_utf8(gk_canvas_t* canvas,
                                           const gk_ttf_font_t* fonts,
                                           uint32_t font_count,
                                           int32_t x, int32_t y,
                                           float pixel_height,
                                           const char* text,
                                           size_t text_length,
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

// NUL-terminated font-chain convenience wrapper.
static inline int32_t gk_canvas_draw_ttf_text_chain(
        gk_canvas_t* canvas, const gk_ttf_font_t* fonts, uint32_t font_count,
        int32_t x, int32_t y, float pixel_height, const char* text,
        uint32_t color_argb) {
    size_t length = 0;
    if (!text) return gk_error_result(GK_ERR_INVAL);
    while (text[length]) length++;
    return gk_canvas_draw_ttf_text_chain_utf8(canvas, fonts, font_count,
                                              x, y, pixel_height,
                                              text, length, color_argb);
}

#endif
