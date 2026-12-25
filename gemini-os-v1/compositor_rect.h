#ifndef COMPOSITOR_RECT_H
#define COMPOSITOR_RECT_H
#include <stdint.h>

// Half-open screen rectangles. Subtraction yields up to four disjoint pieces.
typedef struct { uint32_t x0, y0, x1, y1; } comp_rect_t;

static inline int comp_intersect(comp_rect_t a, comp_rect_t b, comp_rect_t *out) {
    out->x0 = a.x0 > b.x0 ? a.x0 : b.x0;
    out->y0 = a.y0 > b.y0 ? a.y0 : b.y0;
    out->x1 = a.x1 < b.x1 ? a.x1 : b.x1;
    out->y1 = a.y1 < b.y1 ? a.y1 : b.y1;
    return out->x0 < out->x1 && out->y0 < out->y1;
}

static inline int comp_subtract(comp_rect_t a, comp_rect_t cover, comp_rect_t out[4]) {
    comp_rect_t i;
    if (!comp_intersect(a, cover, &i)) { out[0] = a; return 1; }
    int n = 0;
    if (a.y0 < i.y0) out[n++] = (comp_rect_t){a.x0, a.y0, a.x1, i.y0};
    if (i.y1 < a.y1) out[n++] = (comp_rect_t){a.x0, i.y1, a.x1, a.y1};
    if (a.x0 < i.x0) out[n++] = (comp_rect_t){a.x0, i.y0, i.x0, i.y1};
    if (i.x1 < a.x1) out[n++] = (comp_rect_t){i.x1, i.y0, a.x1, i.y1};
    return n;
}
#endif
