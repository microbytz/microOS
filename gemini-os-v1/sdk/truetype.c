#include "include/gemini/truetype.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "vendor/stb_truetype.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#define GK_TTF_MAGIC 0x47545446u /* GTTF */
#define GK_TTF_MAX_ADVANCE 16777216.0f
#define GK_TTF_CACHE_ENTRIES 64u
#define GK_TTF_CACHE_MAX_BITMAP_BYTES 4096u

typedef struct {
    uint32_t magic;
    uint32_t font_index;
    uint32_t cache_key;
    stbtt_fontinfo info;
} gk_ttf_state_t;

typedef struct {
    uint32_t used;
    uint32_t font_key;
    uint32_t glyph;
    uint32_t height_bits;
    uint32_t xshift_bits;
    uint32_t use;
    int width;
    int height;
    int xoff;
    int yoff;
    size_t capacity;
    unsigned char* bitmap;
} gk_ttf_cache_entry_t;

static gk_ttf_cache_entry_t gk_ttf_cache[GK_TTF_CACHE_ENTRIES];
static volatile uint32_t gk_ttf_cache_lock;
static uint32_t gk_ttf_cache_clock;
static volatile uint32_t gk_ttf_next_cache_key;

static void gk_ttf_lock(void) {
    while (__sync_lock_test_and_set(&gk_ttf_cache_lock, 1u)) {
    }
}

static void gk_ttf_unlock(void) {
    __sync_lock_release(&gk_ttf_cache_lock);
}

void gk_ttf_cache_clear(void) {
    gk_ttf_lock();
    for (uint32_t i = 0; i < GK_TTF_CACHE_ENTRIES; i++) {
        free(gk_ttf_cache[i].bitmap);
        memset(&gk_ttf_cache[i], 0, sizeof(gk_ttf_cache[i]));
    }
    gk_ttf_cache_clock = 0;
    gk_ttf_unlock();
}

typedef char gk_ttf_storage_large_enough[
    (sizeof(gk_ttf_font_t) >= sizeof(gk_ttf_state_t)) ? 1 : -1];

static gk_ttf_state_t* gk_ttf_state(gk_ttf_font_t* font) {
    return (gk_ttf_state_t*)(void*)font->opaque;
}

static const gk_ttf_state_t* gk_ttf_const_state(const gk_ttf_font_t* font) {
    return (const gk_ttf_state_t*)(const void*)font->opaque;
}

static int gk_ttf_is_valid(const gk_ttf_font_t* font) {
    if (!font) return 0;
    const gk_ttf_state_t* state = gk_ttf_const_state(font);
    return state->magic == GK_TTF_MAGIC && state->info.data != 0;
}

static int gk_ttf_height_valid(float pixel_height) {
    return pixel_height == pixel_height && pixel_height > 0.0f &&
           pixel_height <= GK_TTF_MAX_PIXEL_HEIGHT;
}

int32_t gk_ttf_init_index(gk_ttf_font_t* font, const void* data,
                          size_t data_size, uint32_t font_index) {
    if (!font || !data || data_size < 12u ||
        font_index > (uint32_t)INT32_MAX)
        return gk_error_result(GK_ERR_INVAL);
    memset(font->opaque, 0, sizeof(font->opaque));
    int offset = stbtt_GetFontOffsetForIndex((const unsigned char*)data,
                                             (int)font_index);
    if (offset < 0) return gk_error_result(GK_ERR_INVAL);
    gk_ttf_state_t* state = gk_ttf_state(font);
    if (!stbtt_InitFont(&state->info, (const unsigned char*)data, offset))
        return gk_error_result(GK_ERR_INVAL);
    state->magic = GK_TTF_MAGIC;
    state->font_index = font_index;
    state->cache_key = __sync_add_and_fetch(&gk_ttf_next_cache_key, 1u);
    return 0;
}

int32_t gk_ttf_init(gk_ttf_font_t* font, const void* data, size_t data_size) {
    return gk_ttf_init_index(font, data, data_size, 0);
}

static float gk_ttf_scale(const gk_ttf_font_t* font, float pixel_height,
                          float* out) {
    const gk_ttf_state_t* state = gk_ttf_const_state(font);
    float scale = stbtt_ScaleForPixelHeight(&state->info, pixel_height);
    if (out) *out = scale;
    return scale;
}

static int32_t gk_ttf_vmetrics(const gk_ttf_font_t* font, float pixel_height,
                               float* scale_out, int* ascent_out,
                               int* descent_out, int* line_gap_out) {
    if (!gk_ttf_is_valid(font) || !gk_ttf_height_valid(pixel_height))
        return gk_error_result(GK_ERR_INVAL);
    const gk_ttf_state_t* state = gk_ttf_const_state(font);
    int ascent, descent, line_gap;
    stbtt_GetFontVMetrics(&state->info, &ascent, &descent, &line_gap);
    if (scale_out)
        gk_ttf_scale(font, pixel_height, scale_out);
    if (ascent_out) *ascent_out = ascent;
    if (descent_out) *descent_out = descent;
    if (line_gap_out) *line_gap_out = line_gap;
    return 0;
}

int32_t gk_ttf_line_height(const gk_ttf_font_t* font, float pixel_height,
                           uint32_t* line_height) {
    if (!line_height) return gk_error_result(GK_ERR_INVAL);
    float scale;
    int ascent, descent, line_gap;
    int32_t result = gk_ttf_vmetrics(font, pixel_height, &scale,
                                     &ascent, &descent, &line_gap);
    if (result < 0) return result;
    float height = (float)(ascent - descent + line_gap) * scale;
    if (!(height >= 1.0f) || height > 4096.0f)
        return gk_error_result(GK_ERR_RANGE);
    *line_height = (uint32_t)ceil((double)height);
    return 0;
}

static int gk_ttf_lookup_glyph(const stbtt_fontinfo* info, uint32_t codepoint) {
    if (codepoint <= 0x10FFFFu) {
        int glyph = stbtt_FindGlyphIndex(info, (int)codepoint);
        if (glyph) return glyph;
    }
    int replacement = stbtt_FindGlyphIndex(info, 0xFFFD);
    if (replacement) return replacement;
    int question = stbtt_FindGlyphIndex(info, '?');
    if (question) return question;
    return 0;
}

static uint32_t gk_ttf_decode_text_char(const uint8_t* text, size_t length,
                                        size_t* position) {
    uint32_t ch = gk_canvas_utf8_decode(text, length, position);
    if (*position >= length) return ch;
    size_t after_mark = *position;
    uint32_t mark = gk_canvas_utf8_decode(text, length, &after_mark);
    uint32_t composed = gk_canvas_compose_latin1(ch, mark);
    if (composed) {
        *position = after_mark;
        return composed;
    }
    return ch;
}

static int gk_ttf_advance(const stbtt_fontinfo* info, int glyph,
                          float scale, float* advance_out) {
    int advance = 0, bearing = 0;
    stbtt_GetGlyphHMetrics(info, glyph, &advance, &bearing);
    *advance_out = (float)advance * scale;
    return advance;
}

static int32_t gk_ttf_validate_text_args(const gk_ttf_font_t* font,
                                         float pixel_height,
                                         const char* text,
                                         size_t text_length) {
    if (!gk_ttf_is_valid(font) || !gk_ttf_height_valid(pixel_height) ||
        (!text && text_length)) {
        return gk_error_result(GK_ERR_INVAL);
    }
    return 0;
}

int32_t gk_ttf_measure_text_utf8(const gk_ttf_font_t* font,
                                 float pixel_height,
                                 const char* text, size_t text_length,
                                 uint32_t* width) {
    if (!width) return gk_error_result(GK_ERR_INVAL);
    *width = 0;
    int32_t valid = gk_ttf_validate_text_args(font, pixel_height,
                                              text, text_length);
    if (valid < 0) return valid;

    const gk_ttf_state_t* state = gk_ttf_const_state(font);
    float scale;
    int32_t result = gk_ttf_vmetrics(font, pixel_height, &scale, 0, 0, 0);
    if (result < 0) return result;
    const stbtt_fontinfo* info = &state->info;
    int space_glyph = stbtt_FindGlyphIndex(info, ' ');
    float space_advance = 0.0f;
    if (space_glyph) gk_ttf_advance(info, space_glyph, scale, &space_advance);
    if (!(space_advance > 0.0f)) space_advance = pixel_height * 0.5f;

    const uint8_t* bytes = (const uint8_t*)text;
    size_t position = 0;
    float line_width = 0.0f, max_width = 0.0f;
    int previous_glyph = 0;
    while (position < text_length) {
        uint32_t ch = gk_ttf_decode_text_char(bytes, text_length, &position);
        if (ch == '\r') continue;
        if (ch == '\n') {
            if (line_width > max_width) max_width = line_width;
            line_width = 0.0f;
            previous_glyph = 0;
            continue;
        }
        if (ch == '\t') {
            line_width += space_advance * 4.0f;
            previous_glyph = 0;
        } else {
            int glyph = gk_ttf_lookup_glyph(info, ch);
            if (previous_glyph && glyph) {
                line_width += (float)stbtt_GetGlyphKernAdvance(
                    info, previous_glyph, glyph) * scale;
            }
            float advance = 0.0f;
            gk_ttf_advance(info, glyph, scale, &advance);
            line_width += advance;
            previous_glyph = glyph;
        }
        if (!(line_width >= 0.0f) || line_width > GK_TTF_MAX_ADVANCE)
            return gk_error_result(GK_ERR_RANGE);
    }
    if (line_width > max_width) max_width = line_width;
    *width = (uint32_t)ceil((double)max_width);
    return 0;
}

static uint32_t gk_ttf_float_bits(float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static void gk_ttf_blend_bitmap(gk_canvas_t* canvas,
                                const unsigned char* bitmap,
                                int width, int height,
                                int left, int top,
                                uint32_t foreground,
                                uint32_t text_alpha) {
    for (int row = 0; row < height; row++) {
        int32_t py = top + row;
        if (py < 0 || py >= (int32_t)canvas->height) continue;
        for (int col = 0; col < width; col++) {
            uint32_t coverage = bitmap[(size_t)row * (size_t)width + (size_t)col];
            int32_t px = left + col;
            if (!coverage || px < 0 || px >= (int32_t)canvas->width) continue;
            uint32_t alpha = (text_alpha * coverage + 127u) / 255u;
            gk_canvas_blend_pixel(canvas, px, py, (alpha << 24) | foreground);
        }
    }
}

static gk_ttf_cache_entry_t* gk_ttf_cache_lookup_locked(
        uint32_t font_key, int glyph, float pixel_height, float xshift,
        int* victim_index) {
    uint32_t height_bits = gk_ttf_float_bits(pixel_height);
    uint32_t xshift_bits = gk_ttf_float_bits(xshift);
    uint32_t oldest_use = UINT32_MAX;
    int invalid_index = -1;
    int oldest_index = -1;
    gk_ttf_cache_entry_t* hit = 0;

    for (uint32_t i = 0; i < GK_TTF_CACHE_ENTRIES; i++) {
        gk_ttf_cache_entry_t* entry = &gk_ttf_cache[i];
        if (!entry->used) {
            if (invalid_index < 0) invalid_index = (int)i;
            continue;
        }
        if (entry->font_key == font_key &&
            entry->glyph == (uint32_t)glyph &&
            entry->height_bits == height_bits &&
            entry->xshift_bits == xshift_bits) {
            hit = entry;
        }
        if (entry->use < oldest_use) {
            oldest_use = entry->use;
            oldest_index = (int)i;
        }
    }
    if (victim_index)
        *victim_index = invalid_index >= 0 ? invalid_index : oldest_index;
    return hit;
}

static int32_t gk_ttf_draw_glyph(gk_canvas_t* canvas,
                                 const stbtt_fontinfo* info,
                                 uint32_t font_key, int glyph,
                                 float scale, float pixel_height,
                                 float xpos, int baseline,
                                 uint32_t foreground,
                                 uint32_t text_alpha) {
    float xfloor = floor((double)xpos);
    float xshift = xpos - xfloor;
    int ix0 = 0, iy0 = 0, ix1 = 0, iy1 = 0;
    stbtt_GetGlyphBitmapBoxSubpixel(info, glyph, scale, scale, xshift, 0.0f,
                                    &ix0, &iy0, &ix1, &iy1);
    int width = ix1 - ix0;
    int height = iy1 - iy0;
    if (width <= 0 || height <= 0) return 0;
    if (width > 4096 || height > 4096 ||
        (uint32_t)width > 4194304u / (uint32_t)height) {
        return gk_error_result(GK_ERR_RANGE);
    }

    size_t size = (size_t)width * (size_t)height;
    int left = (int)xfloor + ix0;
    int top = baseline + iy0;
    if (size <= GK_TTF_CACHE_MAX_BITMAP_BYTES) {
        gk_ttf_lock();
        int victim_index = -1;
        gk_ttf_cache_entry_t* entry = gk_ttf_cache_lookup_locked(
            font_key, glyph, pixel_height, xshift, &victim_index);
        if (!entry) {
            if (victim_index < 0) {
                gk_ttf_unlock();
                return gk_error_result(GK_ERR_NOMEM);
            }
            gk_ttf_cache_entry_t* victim = &gk_ttf_cache[victim_index];
            unsigned char* bitmap = victim->bitmap;
            if (!bitmap || victim->capacity < size) {
                bitmap = (unsigned char*)malloc(size);
                if (!bitmap) {
                    gk_ttf_unlock();
                    return gk_error_result(GK_ERR_NOMEM);
                }
                free(victim->bitmap);
                victim->capacity = size;
            }
            memset(bitmap, 0, size);
            stbtt_MakeGlyphBitmapSubpixel(info, bitmap, width, height, width,
                                          scale, scale, xshift, 0.0f, glyph);
            victim->used = 1;
            victim->font_key = font_key;
            victim->glyph = (uint32_t)glyph;
            victim->height_bits = gk_ttf_float_bits(pixel_height);
            victim->xshift_bits = gk_ttf_float_bits(xshift);
            victim->width = width;
            victim->height = height;
            victim->xoff = ix0;
            victim->yoff = iy0;
            victim->bitmap = bitmap;
            entry = victim;
        }
        entry->use = ++gk_ttf_cache_clock;
        int entry_left = (int)xfloor + entry->xoff;
        int entry_top = baseline + entry->yoff;
        gk_ttf_blend_bitmap(canvas, entry->bitmap, entry->width, entry->height,
                            entry_left, entry_top, foreground, text_alpha);
        gk_ttf_unlock();
        return 0;
    }

    unsigned char* bitmap = (unsigned char*)malloc(size);
    if (!bitmap) return gk_error_result(GK_ERR_NOMEM);
    memset(bitmap, 0, size);
    stbtt_MakeGlyphBitmapSubpixel(info, bitmap, width, height, width,
                                  scale, scale, xshift, 0.0f, glyph);
    gk_ttf_blend_bitmap(canvas, bitmap, width, height, left, top,
                        foreground, text_alpha);
    free(bitmap);
    return 0;
}

int32_t gk_canvas_draw_ttf_text_utf8(gk_canvas_t* canvas,
                                     const gk_ttf_font_t* font,
                                     int32_t x, int32_t y,
                                     float pixel_height,
                                     const char* text, size_t text_length,
                                     uint32_t color_argb) {
    if (!gk_canvas_is_valid(canvas))
        return gk_error_result(GK_ERR_INVAL);
    int32_t valid = gk_ttf_validate_text_args(font, pixel_height,
                                              text, text_length);
    if (valid < 0) return valid;
    if (!text_length || !(color_argb >> 24)) return 0;

    const gk_ttf_state_t* state = gk_ttf_const_state(font);
    const stbtt_fontinfo* info = &state->info;
    float scale;
    int ascent, descent, line_gap;
    int32_t result = gk_ttf_vmetrics(font, pixel_height, &scale,
                                     &ascent, &descent, &line_gap);
    if (result < 0) return result;
    float scaled_ascent = (float)ascent * scale;
    float scaled_line = (float)(ascent - descent + line_gap) * scale;
    if (!(scaled_line >= 1.0f) || scaled_line > 4096.0f)
        return gk_error_result(GK_ERR_RANGE);
    int line_advance = (int)ceil((double)scaled_line);
    int baseline = y + (int)ceil((double)scaled_ascent);

    int space_glyph = stbtt_FindGlyphIndex(info, ' ');
    float space_advance = 0.0f;
    if (space_glyph) gk_ttf_advance(info, space_glyph, scale, &space_advance);
    if (!(space_advance > 0.0f)) space_advance = pixel_height * 0.5f;

    const uint8_t* bytes = (const uint8_t*)text;
    size_t position = 0;
    float xpos = (float)x;
    int32_t line_y_baseline = baseline;
    int previous_glyph = 0;
    uint32_t text_alpha = color_argb >> 24;
    uint32_t foreground = color_argb & 0x00FFFFFFu;

    while (position < text_length) {
        uint32_t ch = gk_ttf_decode_text_char(bytes, text_length, &position);
        if (ch == '\r') continue;
        if (ch == '\n') {
            xpos = (float)x;
            if (line_y_baseline > INT32_MAX - line_advance)
                return gk_error_result(GK_ERR_RANGE);
            line_y_baseline += line_advance;
            previous_glyph = 0;
            continue;
        }
        if (ch == '\t') {
            xpos += space_advance * 4.0f;
            previous_glyph = 0;
            continue;
        }

        int glyph = gk_ttf_lookup_glyph(info, ch);
        if (previous_glyph && glyph) {
            xpos += (float)stbtt_GetGlyphKernAdvance(
                info, previous_glyph, glyph) * scale;
        }
        result = gk_ttf_draw_glyph(canvas, info, state->cache_key, glyph,
                                   scale, pixel_height, xpos,
                                   line_y_baseline, foreground, text_alpha);
        if (result < 0) return result;
        float advance = 0.0f;
        gk_ttf_advance(info, glyph, scale, &advance);
        xpos += advance;
        if (!(xpos >= -GK_TTF_MAX_ADVANCE) || xpos > GK_TTF_MAX_ADVANCE)
            return gk_error_result(GK_ERR_RANGE);
        previous_glyph = glyph;
    }
    return 0;
}
