#ifndef COMPOSITOR_RECT_H
#define COMPOSITOR_RECT_H
#include <stdint.h>

// Half-open screen rectangles. Subtraction yields up to four disjoint pieces.
typedef struct { uint32_t x0, y0, x1, y1; } comp_rect_t;
typedef struct { uint32_t x, y, w, h; } comp_damage_rect_t;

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

static inline uint32_t comp_damage_add(comp_damage_rect_t *regions, uint32_t count,
                                      uint32_t capacity, uint32_t screen_w,
                                      uint32_t screen_h, uint32_t x, uint32_t y,
                                      uint32_t w, uint32_t h, uint8_t *full) {
    if (!regions || !full || !capacity || !w || !h ||
        x >= screen_w || y >= screen_h || *full) return count;
    if (w > screen_w - x) w = screen_w - x;
    if (h > screen_h - y) h = screen_h - y;

    for (;;) {
        int merged = 0;
        for (uint32_t i = 0; i < count; i++) {
            comp_damage_rect_t *r = &regions[i];
            uint32_t right = x + w, bottom = y + h;
            uint32_t rright = r->x + r->w, rbottom = r->y + r->h;
            if (x < rright && r->x < right && y < rbottom && r->y < bottom) {
                uint32_t left = x < r->x ? x : r->x;
                uint32_t top = y < r->y ? y : r->y;
                if (rright > right) right = rright;
                if (rbottom > bottom) bottom = rbottom;
                // Avoid replacing intersecting thin regions with a large repaint.
                uint64_t merged_area = (uint64_t)(right - left) * (bottom - top);
                uint64_t source_area = (uint64_t)r->w * r->h + (uint64_t)w * h;
                if (merged_area > source_area) continue;
                x = left;
                y = top;
                w = right - left;
                h = bottom - top;
                regions[i] = regions[--count];
                merged = 1;
                break;
            }
        }
        if (!merged) break;
    }

    if (count >= capacity) {
        *full = 1;
        return count;
    }
    regions[count++] = (comp_damage_rect_t){x, y, w, h};
    return count;
}
#endif
