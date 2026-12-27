#ifndef GEMINI_CANVAS_H
#define GEMINI_CANVAS_H

#include <stddef.h>
#include <stdint.h>
#include "gemkit.h"
#include "canvas_font8x8.h"

#define GK_BITMAP_FONT_COVERAGE8 0u
#define GK_BITMAP_FONT_MONO1 1u

// Caller-owned 32-bit RGB backing store for software-rendered window contents.
// Drawing colors use 0x00RRGGBB; blend sources use 0xAARRGGBB. The canvas
// does not allocate memory and may use a padded row stride.
typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t* pixels;
    size_t capacity_pixels;
} gk_canvas_t;

typedef struct {
    int32_t x;
    int32_t y;
} gk_canvas_point_t;

typedef struct {
    uint32_t first_char;
    uint32_t glyph_count;
    uint32_t glyph_width;
    uint32_t glyph_height;
    uint32_t advance_x;
    uint32_t line_height;
    uint32_t row_stride_bytes;
    uint32_t glyph_stride_bytes;
    const uint8_t* data;
    size_t data_capacity;
    uint32_t format;
} gk_bitmap_font_t;

static inline int gk_canvas_is_valid(const gk_canvas_t* canvas) {
    if (!canvas || !canvas->pixels || !canvas->width || !canvas->height ||
        canvas->width > 0xFFFFu || canvas->height > 0xFFFFu ||
        canvas->stride < canvas->width) return 0;
    if ((size_t)(canvas->height - 1u) >
        (SIZE_MAX - canvas->width) / canvas->stride) return 0;
    return canvas->capacity_pixels >=
        (size_t)(canvas->height - 1u) * canvas->stride + canvas->width;
}

static inline int gk_canvas_init(gk_canvas_t* canvas, uint32_t width,
                                 uint32_t height, uint32_t stride,
                                 uint32_t* pixels, size_t capacity_pixels) {
    if (!canvas || !pixels || !width || !height || width > 0xFFFFu ||
        height > 0xFFFFu || stride < width ||
        (size_t)(height - 1u) > (SIZE_MAX - width) / stride) {
        return gk_error_result(GK_ERR_INVAL);
    }
    size_t required = (size_t)(height - 1u) * stride + width;
    if (capacity_pixels < required) return gk_error_result(GK_ERR_INVAL);
    canvas->width = width;
    canvas->height = height;
    canvas->stride = stride;
    canvas->pixels = pixels;
    canvas->capacity_pixels = capacity_pixels;
    return 0;
}

static inline void gk_canvas_clear(gk_canvas_t* canvas, uint32_t color) {
    if (!gk_canvas_is_valid(canvas)) return;
    for (uint32_t y = 0; y < canvas->height; y++) {
        uint32_t* row = canvas->pixels + (size_t)y * canvas->stride;
        for (uint32_t x = 0; x < canvas->width; x++) row[x] = color;
    }
}

static inline void gk_canvas_store_pixel(gk_canvas_t* canvas, uint32_t x,
                                         uint32_t y, uint32_t color) {
    canvas->pixels[(size_t)y * canvas->stride + x] = color;
}

static inline void gk_canvas_set_pixel(gk_canvas_t* canvas, int32_t x,
                                       int32_t y, uint32_t color) {
    if (!gk_canvas_is_valid(canvas) || x < 0 || y < 0 ||
        (uint32_t)x >= canvas->width || (uint32_t)y >= canvas->height) return;
    gk_canvas_store_pixel(canvas, (uint32_t)x, (uint32_t)y, color);
}

static inline void gk_canvas_fill_rect64(gk_canvas_t* canvas, int64_t x,
                                         int64_t y, uint64_t width,
                                         uint64_t height, uint32_t color) {
    if (!gk_canvas_is_valid(canvas) || !width || !height) return;
    int64_t right = x + (int64_t)width;
    int64_t bottom = y + (int64_t)height;
    if (right <= 0 || bottom <= 0 || x >= canvas->width ||
        y >= canvas->height) return;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (right > canvas->width) right = canvas->width;
    if (bottom > canvas->height) bottom = canvas->height;
    for (int64_t row = y; row < bottom; row++) {
        uint32_t* dst = canvas->pixels + (size_t)row * canvas->stride + (size_t)x;
        for (int64_t col = x; col < right; col++) *dst++ = color;
    }
}

static inline void gk_canvas_fill_rect(gk_canvas_t* canvas, int32_t x,
                                       int32_t y, uint32_t width,
                                       uint32_t height, uint32_t color) {
    gk_canvas_fill_rect64(canvas, x, y, width, height, color);
}

static inline void gk_canvas_draw_rect(gk_canvas_t* canvas, int32_t x,
                                       int32_t y, uint32_t width,
                                       uint32_t height, uint32_t color) {
    if (!width || !height || !gk_canvas_is_valid(canvas)) return;
    gk_canvas_fill_rect64(canvas, x, y, width, 1, color);
    if (height > 1)
        gk_canvas_fill_rect64(canvas, x, (int64_t)y + height - 1, width, 1, color);
    if (height > 2) {
        gk_canvas_fill_rect64(canvas, x, (int64_t)y + 1, 1, height - 2, color);
        if (width > 1)
            gk_canvas_fill_rect64(canvas, (int64_t)x + width - 1,
                                  (int64_t)y + 1, 1, height - 2, color);
    }
}

static inline uint64_t gk_canvas_isqrt64(uint64_t value) {
    uint64_t root = 0;
    uint64_t bit = (uint64_t)1 << 62;
    while (bit > value) bit >>= 2;
    while (bit) {
        if (value >= root + bit) {
            value -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return root;
}

// Canvas radii are capped at the SDK's 16-bit dimension limit for exact math.
static inline void gk_canvas_fill_ellipse(gk_canvas_t* canvas, int32_t cx,
                                          int32_t cy, uint32_t rx,
                                          uint32_t ry, uint32_t color) {
    if (!gk_canvas_is_valid(canvas) || rx > 0xFFFFu || ry > 0xFFFFu) return;
    if (!ry) {
        gk_canvas_fill_rect64(canvas, (int64_t)cx - rx, cy,
                              (uint64_t)rx * 2u + 1u, 1, color);
        return;
    }

    int64_t top = (int64_t)cy - ry;
    int64_t bottom = (int64_t)cy + ry;
    if (bottom < 0 || top >= canvas->height) return;
    if (top < 0) top = 0;
    if (bottom >= canvas->height) bottom = (int64_t)canvas->height - 1;

    uint64_t rx_squared = (uint64_t)rx * rx;
    uint64_t ry_squared = (uint64_t)ry * ry;
    for (int64_t y = top; y <= bottom; y++) {
        int64_t signed_dy = y - cy;
        uint64_t dy = (uint64_t)(signed_dy < 0 ? -signed_dy : signed_dy);
        uint64_t remaining = ry_squared - dy * dy;
        uint64_t dx_squared = rx_squared * remaining / ry_squared;
        uint64_t dx = gk_canvas_isqrt64(dx_squared);
        int64_t left = (int64_t)cx - (int64_t)dx;
        int64_t right = (int64_t)cx + (int64_t)dx;
        gk_canvas_fill_rect64(canvas, left, y,
                              (uint64_t)(right - left) + 1u, 1, color);
    }
}

static inline void gk_canvas_draw_ellipse(gk_canvas_t* canvas, int32_t cx,
                                          int32_t cy, uint32_t rx,
                                          uint32_t ry, uint32_t color) {
    if (!gk_canvas_is_valid(canvas) || rx > 0xFFFFu || ry > 0xFFFFu) return;
    if (!ry) {
        gk_canvas_fill_rect64(canvas, (int64_t)cx - rx, cy,
                              (uint64_t)rx * 2u + 1u, 1, color);
        return;
    }

    int64_t top = (int64_t)cy - ry;
    int64_t bottom = (int64_t)cy + ry;
    if (bottom < 0 || top >= canvas->height) return;
    if (top < 0) top = 0;
    if (bottom >= canvas->height) bottom = (int64_t)canvas->height - 1;

    uint64_t rx_squared = (uint64_t)rx * rx;
    uint64_t ry_squared = (uint64_t)ry * ry;
    for (int64_t y = top; y <= bottom; y++) {
        int64_t signed_dy = y - cy;
        uint64_t dy = (uint64_t)(signed_dy < 0 ? -signed_dy : signed_dy);
        uint64_t remaining = ry_squared - dy * dy;
        uint64_t dx_squared = rx_squared * remaining / ry_squared;
        uint64_t dx = gk_canvas_isqrt64(dx_squared);
        int64_t left = (int64_t)cx - (int64_t)dx;
        int64_t right = (int64_t)cx + (int64_t)dx;
        if (left >= 0 && left < canvas->width)
            gk_canvas_store_pixel(canvas, (uint32_t)left, (uint32_t)y, color);
        if (right >= 0 && right < canvas->width && right != left)
            gk_canvas_store_pixel(canvas, (uint32_t)right, (uint32_t)y, color);
    }
}

static inline void gk_canvas_fill_circle(gk_canvas_t* canvas, int32_t cx,
                                         int32_t cy, uint32_t radius,
                                         uint32_t color) {
    gk_canvas_fill_ellipse(canvas, cx, cy, radius, radius, color);
}

static inline void gk_canvas_draw_circle(gk_canvas_t* canvas, int32_t cx,
                                         int32_t cy, uint32_t radius,
                                         uint32_t color) {
    gk_canvas_draw_ellipse(canvas, cx, cy, radius, radius, color);
}

static inline int64_t gk_canvas_edge_ceil_x(gk_canvas_point_t a,
                                            gk_canvas_point_t b,
                                            int64_t y) {
    int64_t x0 = a.x, y0 = a.y, x1 = b.x, y1 = b.y;
    if (y0 > y1) {
        int64_t t = x0; x0 = x1; x1 = t;
        t = y0; y0 = y1; y1 = t;
    }
    uint64_t numerator = (uint64_t)(y - y0);
    uint64_t denominator = (uint64_t)(y1 - y0);
    int64_t dx = x1 - x0;
    uint64_t abs_dx = (uint64_t)(dx < 0 ? -dx : dx);
    uint64_t product = abs_dx * numerator;
    uint64_t quotient = product / denominator;
    uint64_t remainder = product % denominator;
    if (dx >= 0)
        return x0 + (int64_t)quotient + (remainder != 0);
    return x0 - (int64_t)quotient;
}

static inline void gk_canvas_draw_line(gk_canvas_t* canvas, int32_t x0,
                                       int32_t y0, int32_t x1, int32_t y1,
                                       uint32_t color);

static inline void gk_canvas_draw_polygon(gk_canvas_t* canvas,
                                          const gk_canvas_point_t* points,
                                          size_t point_count, uint32_t color) {
    if (!gk_canvas_is_valid(canvas) || !points || !point_count) return;
    if (point_count == 1) {
        gk_canvas_set_pixel(canvas, points[0].x, points[0].y, color);
        return;
    }
    size_t edge_count = point_count == 2 ? 1 : point_count;
    for (size_t i = 0; i < edge_count; i++) {
        size_t next = i + 1;
        if (next == point_count) next = 0;
        gk_canvas_draw_line(canvas, points[i].x, points[i].y,
                            points[next].x, points[next].y, color);
    }
}

static inline int32_t gk_canvas_fill_polygon(gk_canvas_t* canvas,
                                              const gk_canvas_point_t* points,
                                              size_t point_count,
                                              int32_t* intersections,
                                              size_t scratch_capacity,
                                              uint32_t color) {
    if (!gk_canvas_is_valid(canvas) || !points || point_count < 3 ||
        !intersections || scratch_capacity < point_count)
        return gk_error_result(GK_ERR_INVAL);

    int64_t min_y = points[0].y, max_y = points[0].y;
    for (size_t i = 1; i < point_count; i++) {
        if (points[i].y < min_y) min_y = points[i].y;
        if (points[i].y > max_y) max_y = points[i].y;
    }
    if (max_y <= 0 || min_y >= canvas->height) return 0;
    if (min_y < 0) min_y = 0;
    if (max_y > canvas->height) max_y = canvas->height;

    for (int64_t y = min_y; y < max_y; y++) {
        size_t count = 0;
        for (size_t i = 0; i < point_count; i++) {
            size_t next = i + 1;
            if (next == point_count) next = 0;
            int64_t y0 = points[i].y, y1 = points[next].y;
            if (y0 == y1 || y < (y0 < y1 ? y0 : y1) ||
                y >= (y0 > y1 ? y0 : y1)) continue;
            intersections[count++] = (int32_t)gk_canvas_edge_ceil_x(
                points[i], points[next], y);
        }
        for (size_t i = 1; i < count; i++) {
            int32_t value = intersections[i];
            size_t j = i;
            while (j && intersections[j - 1] > value) {
                intersections[j] = intersections[j - 1];
                j--;
            }
            intersections[j] = value;
        }
        for (size_t i = 0; i + 1 < count; i += 2) {
            int64_t left = intersections[i];
            int64_t right = intersections[i + 1];
            if (right > left)
                gk_canvas_fill_rect64(canvas, left, y,
                                      (uint64_t)(right - left), 1, color);
        }
    }
    return 0;
}

static inline uint32_t gk_canvas_blend_rgb_value(uint32_t destination,
                                                 uint32_t source_argb) {
    uint32_t alpha = source_argb >> 24;
    if (!alpha) return destination;
    if (alpha == 255u) return source_argb & 0x00FFFFFFu;
    uint32_t inverse = 255u - alpha;
    uint32_t red = (((source_argb >> 16) & 255u) * alpha +
                    ((destination >> 16) & 255u) * inverse + 127u) / 255u;
    uint32_t green = (((source_argb >> 8) & 255u) * alpha +
                      ((destination >> 8) & 255u) * inverse + 127u) / 255u;
    uint32_t blue = ((source_argb & 255u) * alpha +
                     (destination & 255u) * inverse + 127u) / 255u;
    return (red << 16) | (green << 8) | blue;
}

static inline void gk_canvas_blend_pixel(gk_canvas_t* canvas, int32_t x,
                                         int32_t y, uint32_t source_argb) {
    if (!gk_canvas_is_valid(canvas) || x < 0 || y < 0 ||
        (uint32_t)x >= canvas->width || (uint32_t)y >= canvas->height) return;
    size_t index = (size_t)(uint32_t)y * canvas->stride + (uint32_t)x;
    canvas->pixels[index] =
        gk_canvas_blend_rgb_value(canvas->pixels[index], source_argb);
}

static inline void gk_canvas_blend_rect(gk_canvas_t* canvas, int32_t x,
                                        int32_t y, uint32_t width,
                                        uint32_t height, uint32_t source_argb) {
    if (!gk_canvas_is_valid(canvas) || !width || !height ||
        !(source_argb >> 24)) return;
    int64_t left = x, top = y;
    int64_t right = left + width, bottom = top + height;
    if (right <= 0 || bottom <= 0 || left >= canvas->width ||
        top >= canvas->height) return;
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > canvas->width) right = canvas->width;
    if (bottom > canvas->height) bottom = canvas->height;
    uint32_t color = source_argb & 0x00FFFFFFu;
    uint32_t alpha = source_argb >> 24;
    for (int64_t row = top; row < bottom; row++) {
        uint32_t* dst = canvas->pixels + (size_t)row * canvas->stride;
        for (int64_t col = left; col < right; col++)
            dst[col] = alpha == 255u ? color :
                gk_canvas_blend_rgb_value(dst[col], source_argb);
    }
}

static inline int gk_bitmap_font_is_valid(const gk_bitmap_font_t* font) {
    if (!font || !font->data || !font->glyph_count ||
        font->first_char > 255u ||
        font->glyph_count > 256u - font->first_char ||
        !font->glyph_width || !font->glyph_height ||
        font->glyph_width > 0xFFFFu || font->glyph_height > 0xFFFFu ||
        !font->advance_x || !font->line_height ||
        font->format > GK_BITMAP_FONT_MONO1 ||
        !font->glyph_stride_bytes) return 0;
    uint32_t min_row_bytes = font->format == GK_BITMAP_FONT_MONO1 ?
        (font->glyph_width + 7u) / 8u : font->glyph_width;
    if (font->row_stride_bytes < min_row_bytes) return 0;
    if ((size_t)(font->glyph_height - 1u) >
        (SIZE_MAX - min_row_bytes) / font->row_stride_bytes) return 0;
    size_t glyph_bytes =
        (size_t)(font->glyph_height - 1u) * font->row_stride_bytes +
        min_row_bytes;
    if (font->glyph_stride_bytes < glyph_bytes ||
        font->glyph_count > SIZE_MAX / font->glyph_stride_bytes ||
        !font->data) return 0;
    return font->data_capacity >=
        (size_t)font->glyph_count * font->glyph_stride_bytes;
}

static inline int32_t gk_canvas_draw_text(gk_canvas_t* canvas,
                                          const gk_bitmap_font_t* font,
                                          int32_t x, int32_t y,
                                          const char* text,
                                          uint32_t color_argb) {
    if (!gk_canvas_is_valid(canvas) || !gk_bitmap_font_is_valid(font) ||
        !text) return gk_error_result(GK_ERR_INVAL);
    int64_t origin_x = x, cursor_x = x, cursor_y = y;
    uint32_t foreground = color_argb & 0x00FFFFFFu;
    for (size_t pos = 0; text[pos]; pos++) {
        uint32_t ch = (uint8_t)text[pos];
        if (ch == '\r') continue;
        if (ch == '\n') {
            cursor_x = origin_x;
            cursor_y += font->line_height;
            continue;
        }
        if (ch == '\t') {
            cursor_x += (int64_t)font->advance_x * 4;
            continue;
        }
        if (ch < font->first_char ||
            ch - font->first_char >= font->glyph_count) {
            if ('?' < font->first_char ||
                '?' - font->first_char >= font->glyph_count) {
                cursor_x += font->advance_x;
                continue;
            }
            ch = '?';
        }
        uint32_t glyph_index = ch - font->first_char;
        const uint8_t* glyph = font->data +
                               (size_t)glyph_index * font->glyph_stride_bytes;
        uint32_t text_alpha = color_argb >> 24;
        if (text_alpha) {
            for (uint32_t row = 0; row < font->glyph_height; row++) {
                const uint8_t* coverage = glyph +
                    (size_t)row * font->row_stride_bytes;
                int64_t py = cursor_y + row;
                if (py < 0 || py >= canvas->height) continue;
                for (uint32_t col = 0; col < font->glyph_width; col++) {
                    uint32_t mask = font->format == GK_BITMAP_FONT_MONO1 ?
                        ((coverage[col >> 3] & (0x80u >> (col & 7u))) ? 255u : 0u) :
                        coverage[col];
                    int64_t px = cursor_x + col;
                    if (!mask || px < 0 || px >= canvas->width) continue;
                    uint32_t alpha = (text_alpha * mask + 127u) / 255u;
                    uint32_t source = (alpha << 24) | foreground;
                    gk_canvas_blend_pixel(canvas, (int32_t)px, (int32_t)py,
                                          source);
                }
            }
        }
        cursor_x += font->advance_x;
    }
    return 0;
}

static inline const gk_bitmap_font_t* gk_canvas_default_font(void) {
    static const gk_bitmap_font_t font = {
        32, 224, 8, 8, 8, 8, 1, 8,
        (const uint8_t*)gk_canvas_font8x8,
        sizeof(gk_canvas_font8x8),
        GK_BITMAP_FONT_MONO1
    };
    return &font;
}

static inline uint32_t gk_canvas_utf8_decode(const uint8_t* text, size_t length,
                                            size_t* position) {
    size_t start = *position;
    uint8_t a = text[start];
    if (a < 0x80u) {
        *position = start + 1;
        return a;
    }

    uint32_t codepoint;
    size_t count;
    if (a >= 0xC2u && a <= 0xDFu) {
        codepoint = a & 0x1Fu;
        count = 2;
    } else if (a >= 0xE0u && a <= 0xEFu) {
        codepoint = a & 0x0Fu;
        count = 3;
    } else if (a >= 0xF0u && a <= 0xF4u) {
        codepoint = a & 0x07u;
        count = 4;
    } else {
        *position = start + 1;
        return '?';
    }
    if (count > length - start) {
        *position = start + 1;
        return '?';
    }
    for (size_t i = 1; i < count; i++) {
        uint8_t next = text[start + i];
        if ((next & 0xC0u) != 0x80u) {
            *position = start + 1;
            return '?';
        }
        codepoint = (codepoint << 6) | (next & 0x3Fu);
    }
    if ((count == 3 && codepoint < 0x800u) ||
        (count == 4 && codepoint < 0x10000u) ||
        (codepoint >= 0xD800u && codepoint <= 0xDFFFu) ||
        codepoint > 0x10FFFFu) {
        *position = start + count;
        return '?';
    }
    *position = start + count;
    return codepoint;
}

static inline uint32_t gk_canvas_compose_latin1(uint32_t base,
                                               uint32_t mark) {
    switch (mark) {
    case 0x0300:
        switch (base) {
        case 'A': return 0x00C0; case 'E': return 0x00C8;
        case 'I': return 0x00CC; case 'O': return 0x00D2;
        case 'U': return 0x00D9; case 'a': return 0x00E0;
        case 'e': return 0x00E8; case 'i': return 0x00EC;
        case 'o': return 0x00F2; case 'u': return 0x00F9;
        }
        break;
    case 0x0301:
        switch (base) {
        case 'A': return 0x00C1; case 'E': return 0x00C9;
        case 'I': return 0x00CD; case 'O': return 0x00D3;
        case 'U': return 0x00DA; case 'Y': return 0x00DD;
        case 'a': return 0x00E1; case 'e': return 0x00E9;
        case 'i': return 0x00ED; case 'o': return 0x00F3;
        case 'u': return 0x00FA; case 'y': return 0x00FD;
        }
        break;
    case 0x0302:
        switch (base) {
        case 'A': return 0x00C2; case 'E': return 0x00CA;
        case 'I': return 0x00CE; case 'O': return 0x00D4;
        case 'U': return 0x00DB; case 'a': return 0x00E2;
        case 'e': return 0x00EA; case 'i': return 0x00EE;
        case 'o': return 0x00F4; case 'u': return 0x00FB;
        }
        break;
    case 0x0303:
        switch (base) {
        case 'A': return 0x00C3; case 'N': return 0x00D1;
        case 'O': return 0x00D5; case 'a': return 0x00E3;
        case 'n': return 0x00F1; case 'o': return 0x00F5;
        }
        break;
    case 0x0308:
        switch (base) {
        case 'A': return 0x00C4; case 'E': return 0x00CB;
        case 'I': return 0x00CF; case 'O': return 0x00D6;
        case 'U': return 0x00DC; case 'a': return 0x00E4;
        case 'e': return 0x00EB; case 'i': return 0x00EF;
        case 'o': return 0x00F6; case 'u': return 0x00FC;
        case 'y': return 0x00FF;
        }
        break;
    case 0x030A:
        if (base == 'A') return 0x00C5;
        if (base == 'a') return 0x00E5;
        break;
    case 0x0327:
        if (base == 'C') return 0x00C7;
        if (base == 'c') return 0x00E7;
        break;
    default:
        break;
    }
    return 0;
}

// UTF-8 input renders ASCII and Latin-1 glyphs; unsupported scalars and
// malformed sequences use the font's '?' glyph. Common decomposed Latin
// accents are composed without allocating or normalizing the input string.
static inline int32_t gk_canvas_draw_text_utf8(
        gk_canvas_t* canvas, const gk_bitmap_font_t* font,
        int32_t x, int32_t y, const char* text, size_t text_length,
        uint32_t color_argb) {
    if (!gk_canvas_is_valid(canvas) || (!text && text_length))
        return gk_error_result(GK_ERR_INVAL);
    if (!font) font = gk_canvas_default_font();
    if (!gk_bitmap_font_is_valid(font))
        return gk_error_result(GK_ERR_INVAL);

    const uint8_t* bytes = (const uint8_t*)text;
    int64_t origin_x = x, cursor_x = x, cursor_y = y;
    size_t position = 0;
    while (position < text_length) {
        uint32_t codepoint =
            gk_canvas_utf8_decode(bytes, text_length, &position);
        if (codepoint == '\r') continue;
        if (codepoint == '\n') {
            cursor_x = origin_x;
            cursor_y += font->line_height;
            continue;
        }
        if (codepoint == '\t') {
            cursor_x += (int64_t)font->advance_x * 4;
            continue;
        }
        if (codepoint >= 0x0300u && codepoint <= 0x036Fu) continue;

        size_t next_position = position;
        if (position < text_length) {
            uint32_t mark =
                gk_canvas_utf8_decode(bytes, text_length, &next_position);
            uint32_t composed = gk_canvas_compose_latin1(codepoint, mark);
            if (composed) {
                codepoint = composed;
                position = next_position;
            }
        }
        if (codepoint > 255u) codepoint = '?';
        if (cursor_x >= INT32_MIN && cursor_x <= INT32_MAX &&
            cursor_y >= INT32_MIN && cursor_y <= INT32_MAX) {
            char glyph[2] = {(char)codepoint, 0};
            int32_t result = gk_canvas_draw_text(
                canvas, font, (int32_t)cursor_x, (int32_t)cursor_y, glyph,
                color_argb);
            if (result < 0) return result;
        }
        cursor_x += font->advance_x;
    }
    return 0;
}

static inline int32_t gk_canvas_draw_text_default(gk_canvas_t* canvas,
                                                   int32_t x, int32_t y,
                                                   const char* text,
                                                   uint32_t color_argb) {
    if (!text) return gk_error_result(GK_ERR_INVAL);
    size_t length = 0;
    while (text[length]) length++;
    return gk_canvas_draw_text_utf8(canvas, 0, x, y, text, length, color_argb);
}

static inline int32_t gk_canvas_transfer_rect(gk_canvas_t* canvas,
                                              int32_t dst_x, int32_t dst_y,
                                              const uint32_t* source,
                                              uint32_t source_width,
                                              uint32_t source_height,
                                              uint32_t source_stride,
                                              size_t source_capacity,
                                              int32_t src_x, int32_t src_y,
                                              uint32_t width, uint32_t height,
                                              int alpha_blend) {
    if (!gk_canvas_is_valid(canvas) || !source || !source_width ||
        !source_height || source_stride < source_width ||
        (size_t)(source_height - 1u) >
            (SIZE_MAX - source_width) / source_stride)
        return gk_error_result(GK_ERR_INVAL);
    size_t required = (size_t)(source_height - 1u) * source_stride +
                      source_width;
    if (source_capacity < required) return gk_error_result(GK_ERR_INVAL);
    if (!width || !height) return 0;

    int64_t sx = src_x, sy = src_y;
    int64_t right = sx + width, bottom = sy + height;
    int64_t dx = dst_x, dy = dst_y;
    if (sx < 0) { dx -= sx; sx = 0; }
    if (sy < 0) { dy -= sy; sy = 0; }
    if (right > source_width) right = source_width;
    if (bottom > source_height) bottom = source_height;
    if (sx >= right || sy >= bottom) return 0;
    if (dx < 0) { sx -= dx; dx = 0; }
    if (dy < 0) { sy -= dy; dy = 0; }
    if (dx >= canvas->width || dy >= canvas->height ||
        sx >= right || sy >= bottom) return 0;

    uint64_t copy_width = (uint64_t)(right - sx);
    uint64_t copy_height = (uint64_t)(bottom - sy);
    uint64_t dst_width = canvas->width - (uint32_t)dx;
    uint64_t dst_height = canvas->height - (uint32_t)dy;
    if (copy_width > dst_width) copy_width = dst_width;
    if (copy_height > dst_height) copy_height = dst_height;
    for (uint64_t row = 0; row < copy_height; row++) {
        const uint32_t* src = source + (size_t)(sy + (int64_t)row) *
                              source_stride + (size_t)sx;
        uint32_t* dst = canvas->pixels +
                        (size_t)(dy + (int64_t)row) * canvas->stride +
                        (size_t)dx;
        for (uint64_t col = 0; col < copy_width; col++)
            dst[col] = alpha_blend ?
                gk_canvas_blend_rgb_value(dst[col], src[col]) : src[col];
    }
    return 0;
}

static inline int32_t gk_canvas_blit_rect(gk_canvas_t* canvas,
                                           int32_t dst_x, int32_t dst_y,
                                           const uint32_t* source,
                                           uint32_t source_width,
                                           uint32_t source_height,
                                           uint32_t source_stride,
                                           size_t source_capacity,
                                           int32_t src_x, int32_t src_y,
                                           uint32_t width, uint32_t height) {
    return gk_canvas_transfer_rect(canvas, dst_x, dst_y, source, source_width,
                                   source_height, source_stride, source_capacity,
                                   src_x, src_y, width, height, 0);
}

static inline int32_t gk_canvas_blend_blit_rect(
        gk_canvas_t* canvas, int32_t dst_x, int32_t dst_y,
        const uint32_t* source, uint32_t source_width,
        uint32_t source_height, uint32_t source_stride,
        size_t source_capacity, int32_t src_x, int32_t src_y,
        uint32_t width, uint32_t height) {
    return gk_canvas_transfer_rect(canvas, dst_x, dst_y, source, source_width,
                                   source_height, source_stride, source_capacity,
                                   src_x, src_y, width, height, 1);
}

static inline int32_t gk_canvas_blit(gk_canvas_t* canvas,
                                     int32_t dst_x, int32_t dst_y,
                                     const uint32_t* source,
                                     uint32_t source_width,
                                     uint32_t source_height,
                                     uint32_t source_stride,
                                     size_t source_capacity) {
    return gk_canvas_blit_rect(canvas, dst_x, dst_y, source,
                               source_width, source_height, source_stride,
                               source_capacity, 0, 0,
                               source_width, source_height);
}

static inline int32_t gk_canvas_blend_blit(gk_canvas_t* canvas,
                                           int32_t dst_x, int32_t dst_y,
                                           const uint32_t* source,
                                           uint32_t source_width,
                                           uint32_t source_height,
                                           uint32_t source_stride,
                                           size_t source_capacity) {
    return gk_canvas_blend_blit_rect(canvas, dst_x, dst_y, source,
                                     source_width, source_height,
                                     source_stride, source_capacity, 0, 0,
                                     source_width, source_height);
}

static inline int32_t gk_canvas_transfer_scaled(
        gk_canvas_t* canvas, int32_t dst_x, int32_t dst_y,
        uint32_t dst_width, uint32_t dst_height, const uint32_t* source,
        uint32_t source_width, uint32_t source_height,
        uint32_t source_stride, size_t source_capacity, int alpha_blend) {
    if (!gk_canvas_is_valid(canvas) || !source || !source_width ||
        !source_height || source_stride < source_width ||
        (size_t)(source_height - 1u) >
            (SIZE_MAX - source_width) / source_stride)
        return gk_error_result(GK_ERR_INVAL);
    size_t required = (size_t)(source_height - 1u) * source_stride +
                      source_width;
    if (source_capacity < required)
        return gk_error_result(GK_ERR_INVAL);
    if (!dst_width || !dst_height) return 0;

    int64_t left = dst_x, top = dst_y;
    int64_t right = left + dst_width, bottom = top + dst_height;
    if (right <= 0 || bottom <= 0 ||
        left >= canvas->width || top >= canvas->height) return 0;
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > canvas->width) right = canvas->width;
    if (bottom > canvas->height) bottom = canvas->height;

    for (int64_t y = top; y < bottom; y++) {
        uint64_t source_y =
            (uint64_t)(y - (int64_t)dst_y) * source_height / dst_height;
        uint32_t* dst = canvas->pixels + (size_t)y * canvas->stride;
        const uint32_t* src_row =
            source + (size_t)source_y * source_stride;
        for (int64_t x = left; x < right; x++) {
            uint64_t source_x =
                (uint64_t)(x - (int64_t)dst_x) * source_width / dst_width;
            uint32_t pixel = src_row[source_x];
            size_t dst_index = (size_t)x;
            dst[dst_index] = alpha_blend ?
                gk_canvas_blend_rgb_value(dst[dst_index], pixel) : pixel;
        }
    }
    return 0;
}

// Nearest-neighbor scaling. Source storage must not overlap canvas pixels.
static inline int32_t gk_canvas_blit_scaled(
        gk_canvas_t* canvas, int32_t dst_x, int32_t dst_y,
        uint32_t dst_width, uint32_t dst_height, const uint32_t* source,
        uint32_t source_width, uint32_t source_height,
        uint32_t source_stride, size_t source_capacity) {
    return gk_canvas_transfer_scaled(canvas, dst_x, dst_y, dst_width,
                                     dst_height, source, source_width,
                                     source_height, source_stride,
                                     source_capacity, 0);
}

static inline int32_t gk_canvas_blend_blit_scaled(
        gk_canvas_t* canvas, int32_t dst_x, int32_t dst_y,
        uint32_t dst_width, uint32_t dst_height, const uint32_t* source,
        uint32_t source_width, uint32_t source_height,
        uint32_t source_stride, size_t source_capacity) {
    return gk_canvas_transfer_scaled(canvas, dst_x, dst_y, dst_width,
                                     dst_height, source, source_width,
                                     source_height, source_stride,
                                     source_capacity, 1);
}

static inline uint32_t gk_canvas_line_code(const gk_canvas_t* canvas,
                                           int64_t x, int64_t y) {
    uint32_t code = 0;
    if (x < 0) code |= 1u;
    else if (x >= canvas->width) code |= 2u;
    if (y < 0) code |= 4u;
    else if (y >= canvas->height) code |= 8u;
    return code;
}

static inline void gk_canvas_draw_line(gk_canvas_t* canvas, int32_t x0,
                                       int32_t y0, int32_t x1, int32_t y1,
                                       uint32_t color) {
    if (!gk_canvas_is_valid(canvas)) return;
    int64_t ax = x0, ay = y0, bx = x1, by = y1;
    int clipped = 0;
    for (int attempt = 0; attempt < 16; attempt++) {
        uint32_t ca = gk_canvas_line_code(canvas, ax, ay);
        uint32_t cb = gk_canvas_line_code(canvas, bx, by);
        if (!(ca | cb)) {
            clipped = 1;
            break;
        }
        if (ca & cb) return;
        uint32_t c = ca ? ca : cb;
        int64_t x, y;
        if (c & 4u) {
            y = 0;
            x = ax + (bx - ax) * (y - ay) / (by - ay);
        } else if (c & 8u) {
            y = (int64_t)canvas->height - 1;
            x = ax + (bx - ax) * (y - ay) / (by - ay);
        } else if (c & 2u) {
            x = (int64_t)canvas->width - 1;
            y = ay + (by - ay) * (x - ax) / (bx - ax);
        } else {
            x = 0;
            y = ay + (by - ay) * (x - ax) / (bx - ax);
        }
        if (c == ca) {
            ax = x;
            ay = y;
        } else {
            bx = x;
            by = y;
        }
    }
    if (!clipped) return;

    int64_t dx = bx >= ax ? bx - ax : ax - bx;
    int64_t sx = ax < bx ? 1 : -1;
    int64_t dy = by >= ay ? ay - by : by - ay;
    int64_t sy = ay < by ? 1 : -1;
    int64_t error = dx + dy;
    for (;;) {
        gk_canvas_store_pixel(canvas, (uint32_t)ax, (uint32_t)ay, color);
        if (ax == bx && ay == by) break;
        int64_t twice_error = 2 * error;
        if (twice_error >= dy) {
            error += dy;
            ax += sx;
        }
        if (twice_error <= dx) {
            error += dx;
            ay += sy;
        }
    }
}

static inline int32_t gk_canvas_present_rect(gk_canvas_t* canvas, gk_win_t win,
                                              int32_t dst_x, int32_t dst_y,
                                              int32_t src_x, int32_t src_y,
                                              uint32_t width, uint32_t height) {
    if (!win || !gk_canvas_is_valid(canvas)) return gk_error_result(GK_ERR_INVAL);
    if (!width || !height) return 0;

    int64_t sx = src_x, sy = src_y;
    int64_t right = sx + width, bottom = sy + height;
    int64_t dx = dst_x, dy = dst_y;
    if (sx < 0) { dx -= sx; sx = 0; }
    if (sy < 0) { dy -= sy; sy = 0; }
    if (right > canvas->width) right = canvas->width;
    if (bottom > canvas->height) bottom = canvas->height;
    if (sx >= right || sy >= bottom) return 0;
    if (dx < INT32_MIN || dx > INT32_MAX) return 0;

    uint32_t copy_width = (uint32_t)(right - sx);
    uint32_t copy_height = (uint32_t)(bottom - sy);
    const uint32_t* first = canvas->pixels + (size_t)sy * canvas->stride + (size_t)sx;
    if (canvas->stride == canvas->width && sx == 0 &&
        copy_width == canvas->width && dy >= INT32_MIN && dy <= INT32_MAX) {
        return gk_blit(win, (int32_t)dx, (int32_t)dy, copy_width, copy_height, first);
    }

    for (uint32_t row = 0; row < copy_height; row++) {
        int64_t out_y = dy + row;
        if (out_y > INT32_MAX) break;
        if (out_y < INT32_MIN) continue;
        const uint32_t* src = first + (size_t)row * canvas->stride;
        int32_t result = gk_blit(win, (int32_t)dx, (int32_t)out_y,
                                 copy_width, 1, src);
        if (result < 0) return result;
    }
    return 0;
}

static inline int32_t gk_canvas_present_rect_atomic(
        gk_canvas_t* canvas, gk_win_t win, int32_t dst_x, int32_t dst_y,
        int32_t src_x, int32_t src_y, uint32_t width, uint32_t height,
        uint32_t* scratch, size_t scratch_capacity) {
    if (!win || !gk_canvas_is_valid(canvas))
        return gk_error_result(GK_ERR_INVAL);
    if (!width || !height) return 0;

    int64_t sx = src_x, sy = src_y;
    int64_t right = sx + width, bottom = sy + height;
    int64_t dx = dst_x, dy = dst_y;
    if (sx < 0) { dx -= sx; sx = 0; }
    if (sy < 0) { dy -= sy; sy = 0; }
    if (right > canvas->width) right = canvas->width;
    if (bottom > canvas->height) bottom = canvas->height;
    if (sx >= right || sy >= bottom) return 0;
    if (dx < INT32_MIN || dx > INT32_MAX ||
        dy < INT32_MIN || dy > INT32_MAX) return 0;

    uint32_t copy_width = (uint32_t)(right - sx);
    uint32_t copy_height = (uint32_t)(bottom - sy);
    const uint32_t* first = canvas->pixels +
                            (size_t)sy * canvas->stride + (size_t)sx;
    if (canvas->stride == canvas->width && sx == 0 &&
        copy_width == canvas->width)
        return gk_blit(win, (int32_t)dx, (int32_t)dy,
                       copy_width, copy_height, first);

    if (copy_height > SIZE_MAX / copy_width)
        return gk_error_result(GK_ERR_INVAL);
    size_t required = (size_t)copy_width * copy_height;
    if (!scratch || scratch_capacity < required)
        return gk_error_result(GK_ERR_INVAL);
    for (uint32_t row = 0; row < copy_height; row++) {
        const uint32_t* src = first + (size_t)row * canvas->stride;
        uint32_t* dst = scratch + (size_t)row * copy_width;
        for (uint32_t col = 0; col < copy_width; col++) dst[col] = src[col];
    }
    return gk_blit(win, (int32_t)dx, (int32_t)dy,
                   copy_width, copy_height, scratch);
}

static inline int32_t gk_canvas_present(gk_canvas_t* canvas, gk_win_t win,
                                         int32_t dst_x, int32_t dst_y) {
    if (!gk_canvas_is_valid(canvas)) return gk_error_result(GK_ERR_INVAL);
    return gk_canvas_present_rect(canvas, win, dst_x, dst_y, 0, 0,
                                  canvas->width, canvas->height);
}

static inline int32_t gk_canvas_present_atomic(gk_canvas_t* canvas,
                                                gk_win_t win,
                                                int32_t dst_x, int32_t dst_y,
                                                uint32_t* scratch,
                                                size_t scratch_capacity) {
    if (!gk_canvas_is_valid(canvas)) return gk_error_result(GK_ERR_INVAL);
    return gk_canvas_present_rect_atomic(canvas, win, dst_x, dst_y, 0, 0,
                                         canvas->width, canvas->height,
                                         scratch, scratch_capacity);
}

#endif
