#ifndef GEMINI_CANVAS_BRIDGE_H
#define GEMINI_CANVAS_BRIDGE_H

#include "canvas.h"

typedef enum {
    GK_CANVAS_OP_CLEAR = 1,
    GK_CANVAS_OP_SET_PIXEL,
    GK_CANVAS_OP_FILL_RECT,
    GK_CANVAS_OP_DRAW_RECT,
    GK_CANVAS_OP_DRAW_LINE,
    GK_CANVAS_OP_FILL_ELLIPSE,
    GK_CANVAS_OP_DRAW_ELLIPSE,
    GK_CANVAS_OP_DRAW_POLYGON,
    GK_CANVAS_OP_FILL_POLYGON,
    GK_CANVAS_OP_BLEND_PIXEL,
    GK_CANVAS_OP_BLEND_RECT,
    GK_CANVAS_OP_BLIT_RECT,
    GK_CANVAS_OP_BLEND_BLIT_RECT,
    GK_CANVAS_OP_BLIT_SCALED,
    GK_CANVAS_OP_BLEND_BLIT_SCALED,
    GK_CANVAS_OP_DRAW_TEXT,
    GK_CANVAS_OP_DRAW_TEXT_DEFAULT,
    GK_CANVAS_OP_PRESENT,
    GK_CANVAS_OP_PRESENT_RECT,
    GK_CANVAS_OP_PRESENT_ATOMIC,
    GK_CANVAS_OP_PRESENT_RECT_ATOMIC,
    // TrueType operations. These are handled by gk_ttf_bridge_dispatch in
    // truetype.c, NOT by gk_canvas_bridge_dispatch (which rejects them), so
    // canvas-only apps never pay for the font renderer. WASM guests use the
    // same op numbers through the host driver's ttf-aware dispatch.
    GK_CANVAS_OP_TTF_VALIDATE,
    GK_CANVAS_OP_TTF_INIT,
    GK_CANVAS_OP_TTF_INIT_CHECKED,
    GK_CANVAS_OP_TTF_LINE_HEIGHT,
    GK_CANVAS_OP_TTF_MEASURE,
    GK_CANVAS_OP_TTF_DRAW,
    GK_CANVAS_OP_TTF_CACHE_CLEAR
} gk_canvas_op_t;

typedef struct {
    uint32_t op;
    int32_t a[8];
    uint32_t u[8];
    const uint32_t* source;
    uint32_t source_width;
    uint32_t source_height;
    uint32_t source_stride;
    size_t source_capacity;
    const gk_canvas_point_t* points;
    size_t point_count;
    int32_t* intersections;
    size_t intersection_capacity;
    const gk_bitmap_font_t* font;
    const uint8_t* text;
    size_t text_length;
    uint32_t color;
    gk_win_t window;
    uint32_t* present_scratch;
    size_t present_scratch_capacity;
    // TrueType operation fields. ttf_fonts points at caller-owned contiguous
    // gk_ttf_font_t storage (GK_TTF_STORAGE_WORDS machine words per handle):
    // init ops write one handle at index 0; measure/draw treat it as a
    // fallback chain of ttf_font_count (1..16) initialized handles. The font
    // bytes at ttf_data must outlive handles initialized from them.
    // ttf_pixel_height_bits carries the float pixel height bit pattern so
    // the struct stays free of floating-point ABI concerns. ttf_result
    // receives measured widths and line heights.
    void* ttf_fonts;
    uint32_t ttf_font_count;
    const void* ttf_data;
    size_t ttf_data_size;
    uint32_t ttf_font_index;
    uint32_t ttf_pixel_height_bits;
    uint32_t* ttf_result;
} gk_canvas_request_t;

// TrueType bridge dispatch, implemented in truetype.c. Handles
// GK_CANVAS_OP_TTF_* operations and rejects everything else. Applications
// linking this in also need the truetype.o object; canvas-only applications
// can use gk_canvas_bridge_dispatch alone.
int32_t gk_ttf_bridge_dispatch(gk_canvas_t* canvas,
                               const gk_canvas_request_t* request);

int32_t gk_canvas_bridge_dispatch(gk_canvas_t* canvas,
                                  const gk_canvas_request_t* request);

#endif
