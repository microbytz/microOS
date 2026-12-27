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
    GK_CANVAS_OP_PRESENT_RECT_ATOMIC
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
} gk_canvas_request_t;

int32_t gk_canvas_bridge_dispatch(gk_canvas_t* canvas,
                                  const gk_canvas_request_t* request);

#endif
