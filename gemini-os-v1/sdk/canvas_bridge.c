#include "include/gemini/canvas_bridge.h"

int32_t gk_canvas_bridge_dispatch(gk_canvas_t* canvas,
                                  const gk_canvas_request_t* request) {
    if (!request) return gk_error_result(GK_ERR_INVAL);
    switch (request->op) {
    case GK_CANVAS_OP_CLEAR:
        gk_canvas_clear(canvas, request->color);
        return 0;
    case GK_CANVAS_OP_SET_PIXEL:
        gk_canvas_set_pixel(canvas, request->a[0], request->a[1], request->color);
        return 0;
    case GK_CANVAS_OP_FILL_RECT:
        gk_canvas_fill_rect(canvas, request->a[0], request->a[1],
                            request->u[0], request->u[1], request->color);
        return 0;
    case GK_CANVAS_OP_DRAW_RECT:
        gk_canvas_draw_rect(canvas, request->a[0], request->a[1],
                            request->u[0], request->u[1], request->color);
        return 0;
    case GK_CANVAS_OP_DRAW_LINE:
        gk_canvas_draw_line(canvas, request->a[0], request->a[1],
                            request->a[2], request->a[3], request->color);
        return 0;
    case GK_CANVAS_OP_FILL_ELLIPSE:
        gk_canvas_fill_ellipse(canvas, request->a[0], request->a[1],
                               request->u[0], request->u[1], request->color);
        return 0;
    case GK_CANVAS_OP_DRAW_ELLIPSE:
        gk_canvas_draw_ellipse(canvas, request->a[0], request->a[1],
                               request->u[0], request->u[1], request->color);
        return 0;
    case GK_CANVAS_OP_DRAW_POLYGON:
        gk_canvas_draw_polygon(canvas, request->points, request->point_count,
                               request->color);
        return 0;
    case GK_CANVAS_OP_FILL_POLYGON:
        return gk_canvas_fill_polygon(canvas, request->points,
                                      request->point_count,
                                      request->intersections,
                                      request->intersection_capacity,
                                      request->color);
    case GK_CANVAS_OP_BLEND_PIXEL:
        gk_canvas_blend_pixel(canvas, request->a[0], request->a[1],
                              request->color);
        return 0;
    case GK_CANVAS_OP_BLEND_RECT:
        gk_canvas_blend_rect(canvas, request->a[0], request->a[1],
                             request->u[0], request->u[1], request->color);
        return 0;
    case GK_CANVAS_OP_BLIT_RECT:
        return gk_canvas_blit_rect(canvas, request->a[0], request->a[1],
                                   request->source, request->source_width,
                                   request->source_height, request->source_stride,
                                   request->source_capacity, request->a[2],
                                   request->a[3], request->u[0], request->u[1]);
    case GK_CANVAS_OP_BLEND_BLIT_RECT:
        return gk_canvas_blend_blit_rect(
            canvas, request->a[0], request->a[1], request->source,
            request->source_width, request->source_height,
            request->source_stride, request->source_capacity, request->a[2],
            request->a[3], request->u[0], request->u[1]);
    case GK_CANVAS_OP_BLIT_SCALED:
        return gk_canvas_blit_scaled(
            canvas, request->a[0], request->a[1], request->u[0], request->u[1],
            request->source, request->source_width, request->source_height,
            request->source_stride, request->source_capacity);
    case GK_CANVAS_OP_BLEND_BLIT_SCALED:
        return gk_canvas_blend_blit_scaled(
            canvas, request->a[0], request->a[1], request->u[0], request->u[1],
            request->source, request->source_width, request->source_height,
            request->source_stride, request->source_capacity);
    case GK_CANVAS_OP_DRAW_TEXT:
        if (!request->font) return gk_error_result(GK_ERR_INVAL);
        return gk_canvas_draw_text_utf8(
            canvas, request->font, request->a[0], request->a[1],
            (const char*)request->text, request->text_length, request->color);
    case GK_CANVAS_OP_DRAW_TEXT_DEFAULT:
        return gk_canvas_draw_text_utf8(
            canvas, 0, request->a[0], request->a[1],
            (const char*)request->text, request->text_length, request->color);
#ifdef GEMINI_CANVAS_NO_PRESENT_SYSCALL
    case GK_CANVAS_OP_PRESENT:
    case GK_CANVAS_OP_PRESENT_RECT:
    case GK_CANVAS_OP_PRESENT_ATOMIC:
    case GK_CANVAS_OP_PRESENT_RECT_ATOMIC:
        return gk_error_result(GK_ERR_INVAL);
#else
    case GK_CANVAS_OP_PRESENT:
        return gk_canvas_present(canvas, request->window,
                                 request->a[0], request->a[1]);
    case GK_CANVAS_OP_PRESENT_RECT:
        return gk_canvas_present_rect(canvas, request->window,
                                      request->a[0], request->a[1],
                                      request->a[2], request->a[3],
                                      request->u[0], request->u[1]);
    case GK_CANVAS_OP_PRESENT_ATOMIC:
        return gk_canvas_present_atomic(canvas, request->window,
                                        request->a[0], request->a[1],
                                        request->present_scratch,
                                        request->present_scratch_capacity);
    case GK_CANVAS_OP_PRESENT_RECT_ATOMIC:
        return gk_canvas_present_rect_atomic(
            canvas, request->window, request->a[0], request->a[1],
            request->a[2], request->a[3], request->u[0], request->u[1],
            request->present_scratch, request->present_scratch_capacity);
#endif
    default:
        return gk_error_result(GK_ERR_INVAL);
    }
}
