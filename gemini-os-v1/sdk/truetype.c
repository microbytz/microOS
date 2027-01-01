#include "include/gemini/truetype.h"
#include "include/gemini/canvas_bridge.h"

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
    uint32_t checked;
    size_t data_size;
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

static void gk_ttf_layout_cache_clear_locked(void);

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
    gk_ttf_layout_cache_clear_locked();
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


#define GK_TTF_MAX_TABLES 256u
#define GK_TTF_MAX_CMAP_RECORDS 64u
#define GK_TTF_MAX_GLYPH_BYTES 1048576u
#define GK_TTF_MAX_COMPOSITE_DEPTH 32u

typedef struct {
    uint32_t offset;
    uint32_t length;
    int present;
} gk_ttf_table_t;

typedef struct {
    gk_ttf_table_t cmap;
    gk_ttf_table_t head;
    gk_ttf_table_t hhea;
    gk_ttf_table_t hmtx;
    gk_ttf_table_t maxp;
    gk_ttf_table_t loca;
    gk_ttf_table_t glyf;
} gk_ttf_tables_t;

static uint16_t gk_ttf_be16(const uint8_t* p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static int16_t gk_ttf_sbe16(const uint8_t* p) {
    return (int16_t)gk_ttf_be16(p);
}

static uint32_t gk_ttf_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

static int gk_ttf_range_ok(size_t position, size_t length, size_t size) {
    return position <= size && length <= size - position;
}

static uint32_t gk_ttf_tag(const char tag[4]) {
    return ((uint32_t)(uint8_t)tag[0] << 24) |
           ((uint32_t)(uint8_t)tag[1] << 16) |
           ((uint32_t)(uint8_t)tag[2] << 8) |
           (uint8_t)tag[3];
}

static int32_t gk_ttf_resolve_font_offset(const uint8_t* data,
                                           size_t data_size,
                                           uint32_t font_index,
                                           uint32_t* fontstart_out) {
    if (!data || !fontstart_out || data_size < 12u ||
        data_size > (size_t)INT32_MAX || font_index > 4095u)
        return gk_error_result(GK_ERR_INVAL);
    uint32_t tag = gk_ttf_be32(data);
    uint32_t fontstart = UINT32_MAX;
    if (tag == gk_ttf_tag("ttcf")) {
        uint32_t version = gk_ttf_be32(data + 4);
        uint32_t count = gk_ttf_be32(data + 8);
        if ((version != 0x00010000u && version != 0x00020000u) ||
            !count || count > 4096u || font_index >= count ||
            !gk_ttf_range_ok(12u, (size_t)count * 4u, data_size))
            return gk_error_result(GK_ERR_INVAL);
        fontstart = gk_ttf_be32(data + 12u + (size_t)font_index * 4u);
    } else if ((tag == 0x00010000u || tag == gk_ttf_tag("true")) &&
               font_index == 0) {
        fontstart = 0;
    }
    if (fontstart == UINT32_MAX ||
        !gk_ttf_range_ok(fontstart, 12u, data_size))
        return gk_error_result(GK_ERR_INVAL);
    *fontstart_out = fontstart;
    return 0;
}

static int gk_ttf_store_table(gk_ttf_tables_t* tables, uint32_t tag,
                              uint32_t offset, uint32_t length) {
    gk_ttf_table_t* table = 0;
    if (tag == gk_ttf_tag("cmap")) table = &tables->cmap;
    else if (tag == gk_ttf_tag("head")) table = &tables->head;
    else if (tag == gk_ttf_tag("hhea")) table = &tables->hhea;
    else if (tag == gk_ttf_tag("hmtx")) table = &tables->hmtx;
    else if (tag == gk_ttf_tag("maxp")) table = &tables->maxp;
    else if (tag == gk_ttf_tag("loca")) table = &tables->loca;
    else if (tag == gk_ttf_tag("glyf")) table = &tables->glyf;
    if (!table) return 1;
    if (table->present) return 0;
    table->present = 1;
    table->offset = offset;
    table->length = length;
    return 1;
}

static int32_t gk_ttf_read_tables(const uint8_t* data, size_t data_size,
                                  uint32_t fontstart,
                                  gk_ttf_tables_t* tables) {
    memset(tables, 0, sizeof(*tables));
    if (!gk_ttf_range_ok(fontstart, 12u, data_size))
        return gk_error_result(GK_ERR_INVAL);
    const uint8_t* directory = data + fontstart;
    uint32_t scaler = gk_ttf_be32(directory);
    if (scaler != 0x00010000u && scaler != gk_ttf_tag("true"))
        return gk_error_result(GK_ERR_INVAL);
    uint32_t count = gk_ttf_be16(directory + 4);
    if (!count || count > GK_TTF_MAX_TABLES ||
        !gk_ttf_range_ok((size_t)fontstart + 12u, (size_t)count * 16u,
                         data_size))
        return gk_error_result(GK_ERR_INVAL);
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* record = directory + 12u + (size_t)i * 16u;
        uint32_t tag = gk_ttf_be32(record);
        uint32_t offset = gk_ttf_be32(record + 8);
        uint32_t length = gk_ttf_be32(record + 12);
        if (!gk_ttf_range_ok(offset, length, data_size) ||
            offset > (uint32_t)INT32_MAX || length > (uint32_t)INT32_MAX)
            return gk_error_result(GK_ERR_INVAL);
        if (!gk_ttf_store_table(tables, tag, offset, length))
            return gk_error_result(GK_ERR_INVAL);
    }
    if (!tables->cmap.present || !tables->head.present ||
        !tables->hhea.present || !tables->hmtx.present ||
        !tables->maxp.present || !tables->loca.present ||
        !tables->glyf.present)
        return gk_error_result(GK_ERR_INVAL);
    return 0;
}

static int gk_ttf_power2_floor(uint32_t value, uint32_t* power,
                               uint32_t* selector) {
    if (!value) return 0;
    uint32_t p = 1, s = 0;
    while (p <= value / 2u) {
        p *= 2u;
        s++;
    }
    *power = p;
    *selector = s;
    return 1;
}

static int gk_ttf_validate_cmap4(const uint8_t* subtable, size_t available,
                                 uint32_t num_glyphs) {
    if (available < 16u) return 0;
    uint32_t length = gk_ttf_be16(subtable + 2);
    if (length < 16u || length > available) return 0;
    uint32_t segcount_x2 = gk_ttf_be16(subtable + 6);
    if (!segcount_x2 || (segcount_x2 & 1u)) return 0;
    uint32_t segcount = segcount_x2 / 2u;
    if (segcount > 4096u) return 0;
    uint32_t power = 0, selector = 0;
    if (!gk_ttf_power2_floor(segcount, &power, &selector)) return 0;
    if (gk_ttf_be16(subtable + 8) != power * 2u ||
        gk_ttf_be16(subtable + 10) != selector ||
        gk_ttf_be16(subtable + 12) != segcount * 2u - power * 2u)
        return 0;
    uint32_t minimum = 16u + segcount * 8u;
    if (length < minimum) return 0;

    size_t end_base = 14u;
    size_t pad = end_base + (size_t)segcount * 2u;
    size_t start_base = pad + 2u;
    size_t delta_base = start_base + (size_t)segcount * 2u;
    size_t range_base = delta_base + (size_t)segcount * 2u;
    if (gk_ttf_be16(subtable + pad) != 0) return 0;
    uint32_t previous_end = 0;
    for (uint32_t i = 0; i < segcount; i++) {
        uint32_t end = gk_ttf_be16(subtable + end_base + (size_t)i * 2u);
        uint32_t start = gk_ttf_be16(subtable + start_base + (size_t)i * 2u);
        uint32_t range_offset = gk_ttf_be16(subtable + range_base + (size_t)i * 2u);
        if (start > end) return 0;
        if (i && end < previous_end) return 0;
        if (i && start <= previous_end && end != 0xffffu) return 0;
        previous_end = end;
        uint32_t span = end - start;
        uint32_t delta = gk_ttf_be16(subtable + delta_base +
                                     (size_t)i * 2u);
        if (range_offset) {
            uint64_t glyph_position = (uint64_t)range_base + (uint64_t)i * 2u +
                                      range_offset + (uint64_t)span * 2u;
            if (glyph_position + 1u >= length) return 0;
            for (uint32_t cp = start; cp <= end; cp++) {
                size_t position = range_base + (size_t)i * 2u +
                                  range_offset + (size_t)(cp - start) * 2u;
                uint32_t stored = gk_ttf_be16(subtable + position);
                // In the idRangeOffset form, zero is the missing-glyph
                // sentinel and nonzero entries receive idDelta afterwards.
                if (stored && ((stored + delta) & 0xffffu) >= num_glyphs)
                    return 0;
            }
        } else {
            for (uint32_t cp = start; cp <= end; cp++) {
                if (((cp + delta) & 0xffffu) >= num_glyphs)
                    return 0;
            }
        }
    }
    if (gk_ttf_be16(subtable + end_base + (size_t)(segcount - 1u) * 2u) !=
        0xffffu)
        return 0;
    return 1;
}

static int gk_ttf_validate_cmap_subtable(const uint8_t* subtable,
                                         size_t available,
                                         uint32_t num_glyphs) {
    if (available < 2u) return 0;
    uint32_t format = gk_ttf_be16(subtable);
    if (format == 0) {
        if (available < 4u) return 0;
        uint32_t length = gk_ttf_be16(subtable + 2);
        if (length < 262u || length > available) return 0;
        for (uint32_t i = 0; i < 256u; i++)
            if (subtable[6u + i] >= num_glyphs) return 0;
        return 1;
    }
    if (format == 6) {
        if (available < 10u) return 0;
        uint32_t length = gk_ttf_be16(subtable + 2);
        uint32_t count = gk_ttf_be16(subtable + 8);
        if (length < 10u || length > available ||
            (uint64_t)count * 2u + 10u > length)
            return 0;
        for (uint32_t i = 0; i < count; i++)
            if (gk_ttf_be16(subtable + 10u + (size_t)i * 2u) >= num_glyphs)
                return 0;
        return 1;
    }
    if (format == 4)
        return gk_ttf_validate_cmap4(subtable, available, num_glyphs);
    if (format == 12 || format == 13) {
        if (available < 16u) return 0;
        uint32_t length = gk_ttf_be32(subtable + 4);
        uint32_t groups = gk_ttf_be32(subtable + 12);
        if (length < 16u || length > available ||
            (uint64_t)groups * 12u + 16u > length)
            return 0;
        uint32_t previous_end = 0;
        for (uint32_t i = 0; i < groups; i++) {
            const uint8_t* group = subtable + 16u + (size_t)i * 12u;
            uint32_t start = gk_ttf_be32(group);
            uint32_t end = gk_ttf_be32(group + 4);
            uint32_t first_glyph = gk_ttf_be32(group + 8);
            if (start > end || end > 0x10ffffu) return 0;
            if (i && start <= previous_end) return 0;
            if (format == 12) {
                uint64_t last_glyph = (uint64_t)first_glyph +
                                      (uint64_t)(end - start);
                if (last_glyph >= num_glyphs) return 0;
            } else if (first_glyph >= num_glyphs) {
                return 0;
            }
            previous_end = end;
        }
        return 1;
    }
    return 0;
}

static int32_t gk_ttf_validate_cmap(const uint8_t* data,
                                    const gk_ttf_table_t* cmap,
                                    uint32_t num_glyphs) {
    if (cmap->length < 4u) return gk_error_result(GK_ERR_INVAL);
    const uint8_t* table = data + cmap->offset;
    uint32_t count = gk_ttf_be16(table + 2);
    if (!count || count > GK_TTF_MAX_CMAP_RECORDS ||
        (uint64_t)count * 8u + 4u > cmap->length)
        return gk_error_result(GK_ERR_INVAL);
    uint32_t selected = UINT32_MAX;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* record = table + 4u + (size_t)i * 8u;
        uint32_t platform = gk_ttf_be16(record);
        uint32_t encoding = gk_ttf_be16(record + 2);
        uint32_t offset = gk_ttf_be32(record + 4);
        int supported_source = 0;
        if (platform == 3u && (encoding == 1u || encoding == 10u))
            supported_source = 1;
        else if (platform == 0u)
            supported_source = 1;
        if (supported_source) selected = offset;
    }
    if (selected == UINT32_MAX || selected >= cmap->length ||
        !gk_ttf_validate_cmap_subtable(table + selected,
                                       cmap->length - selected,
                                       num_glyphs))
        return gk_error_result(GK_ERR_INVAL);
    (void)data;
    return 0;
}

static uint32_t gk_ttf_loca_offset(const uint8_t* data,
                                   const gk_ttf_tables_t* tables,
                                   uint32_t index, uint32_t long_format) {
    const uint8_t* loca = data + tables->loca.offset;
    if (long_format)
        return gk_ttf_be32(loca + (size_t)index * 4u);
    return (uint32_t)gk_ttf_be16(loca + (size_t)index * 2u) * 2u;
}

static int32_t gk_ttf_validate_glyph(const uint8_t* data,
                                     const gk_ttf_tables_t* tables,
                                     uint32_t num_glyphs,
                                     uint32_t long_loca,
                                     uint32_t glyph,
                                     uint8_t* states,
                                     uint32_t depth) {
    if (glyph >= num_glyphs) return gk_error_result(GK_ERR_INVAL);
    if (states[glyph] == 1u) return gk_error_result(GK_ERR_INVAL);
    if (states[glyph] == 2u) return 0;
    if (depth > GK_TTF_MAX_COMPOSITE_DEPTH)
        return gk_error_result(GK_ERR_INVAL);
    states[glyph] = 1u;

    uint32_t first = gk_ttf_loca_offset(data, tables, glyph, long_loca);
    uint32_t last = gk_ttf_loca_offset(data, tables, glyph + 1u, long_loca);
    size_t start = (size_t)tables->glyf.offset + first;
    size_t end = (size_t)tables->glyf.offset + last;
    if (first == last) {
        states[glyph] = 2u;
        return 0;
    }
    if (last < first || last - first < 10u ||
        last - first > GK_TTF_MAX_GLYPH_BYTES)
        return gk_error_result(GK_ERR_INVAL);

    int32_t contours = gk_ttf_sbe16(data + start);
    if (contours > 0) {
        size_t contour_count = (size_t)contours;
        if (10u + contour_count * 2u + 2u > end - start)
            return gk_error_result(GK_ERR_INVAL);
        const uint8_t* endpoints = data + start + 10u;
        uint32_t previous = 0;
        for (size_t i = 0; i < contour_count; i++) {
            uint32_t point = gk_ttf_be16(endpoints + i * 2u);
            if (i && point <= previous) return gk_error_result(GK_ERR_INVAL);
            previous = point;
        }
        uint32_t point_count = previous + 1u;
        size_t position = start + 10u + contour_count * 2u;
        uint32_t instruction_count = gk_ttf_be16(data + position);
        position += 2u;
        if (!gk_ttf_range_ok(position, instruction_count, end))
            return gk_error_result(GK_ERR_INVAL);
        position += instruction_count;

        uint32_t flags_seen = 0;
        uint64_t xbytes = 0, ybytes = 0;
        while (flags_seen < point_count) {
            if (position >= end) return gk_error_result(GK_ERR_INVAL);
            uint32_t flags = data[position++];
            uint32_t repeat = 1;
            if (flags & 8u) {
                if (position >= end) return gk_error_result(GK_ERR_INVAL);
                repeat += data[position++];
            }
            if (repeat > point_count - flags_seen)
                return gk_error_result(GK_ERR_INVAL);
            flags_seen += repeat;
            if (flags & 2u) xbytes += repeat;
            else if (!(flags & 16u)) xbytes += (uint64_t)repeat * 2u;
            if (flags & 4u) ybytes += repeat;
            else if (!(flags & 32u)) ybytes += (uint64_t)repeat * 2u;
        }
        if ((uint64_t)(end - position) < xbytes + ybytes)
            return gk_error_result(GK_ERR_INVAL);
    } else if (contours < 0) {
        size_t position = start + 10u;
        uint32_t flags = 0;
        for (;;) {
            if (!gk_ttf_range_ok(position, 4u, end))
                return gk_error_result(GK_ERR_INVAL);
            flags = gk_ttf_be16(data + position);
            uint32_t component = gk_ttf_be16(data + position + 2u);
            position += 4u;
            if (component >= num_glyphs)
                return gk_error_result(GK_ERR_INVAL);
            if (flags & 1u) {
                if (!gk_ttf_range_ok(position, 4u, end))
                    return gk_error_result(GK_ERR_INVAL);
                position += 4u;
            } else {
                if (!gk_ttf_range_ok(position, 2u, end))
                    return gk_error_result(GK_ERR_INVAL);
                position += 2u;
            }
            if (flags & 8u) {
                if (!gk_ttf_range_ok(position, 2u, end))
                    return gk_error_result(GK_ERR_INVAL);
                position += 2u;
            } else if (flags & 64u) {
                if (!gk_ttf_range_ok(position, 4u, end))
                    return gk_error_result(GK_ERR_INVAL);
                position += 4u;
            } else if (flags & 128u) {
                if (!gk_ttf_range_ok(position, 8u, end))
                    return gk_error_result(GK_ERR_INVAL);
                position += 8u;
            }
            int32_t component_result = gk_ttf_validate_glyph(
                data, tables, num_glyphs, long_loca, component, states,
                depth + 1u);
            if (component_result < 0) return component_result;
            if (!(flags & 32u)) break;
        }
        if (flags & 256u) {
            if (!gk_ttf_range_ok(position, 2u, end))
                return gk_error_result(GK_ERR_INVAL);
            uint32_t instruction_count = gk_ttf_be16(data + position);
            position += 2u;
            if (!gk_ttf_range_ok(position, instruction_count, end))
                return gk_error_result(GK_ERR_INVAL);
        }
    }

    states[glyph] = 2u;
    return 0;
}

int32_t gk_ttf_validate(const void* data_ptr, size_t data_size,
                        uint32_t font_index) {
    const uint8_t* data = (const uint8_t*)data_ptr;
    uint32_t fontstart = 0;
    int32_t result = gk_ttf_resolve_font_offset(data, data_size, font_index,
                                                &fontstart);
    if (result < 0) return result;
    gk_ttf_tables_t tables;
    result = gk_ttf_read_tables(data, data_size, fontstart, &tables);
    if (result < 0) return result;

    if (tables.head.length < 54u || tables.hhea.length < 36u ||
        tables.maxp.length < 6u)
        return gk_error_result(GK_ERR_INVAL);
    uint32_t num_glyphs = gk_ttf_be16(data + tables.maxp.offset + 4u);
    uint32_t long_loca = gk_ttf_be16(data + tables.head.offset + 50u);
    uint32_t long_metrics = gk_ttf_be16(data + tables.hhea.offset + 34u);
    if (!num_glyphs || long_loca > 1u || !long_metrics ||
        long_metrics > num_glyphs)
        return gk_error_result(GK_ERR_INVAL);
    uint64_t loca_size = (uint64_t)(num_glyphs + 1u) *
                         (long_loca ? 4u : 2u);
    uint64_t hmtx_size = (uint64_t)long_metrics * 4u +
                         (uint64_t)(num_glyphs - long_metrics) * 2u;
    if (loca_size > tables.loca.length || hmtx_size > tables.hmtx.length)
        return gk_error_result(GK_ERR_INVAL);
    result = gk_ttf_validate_cmap(data, &tables.cmap, num_glyphs);
    if (result < 0) return result;

    uint32_t previous = 0;
    for (uint32_t i = 0; i <= num_glyphs; i++) {
        uint32_t offset = gk_ttf_loca_offset(data, &tables, i, long_loca);
        if (offset > tables.glyf.length || (i && offset < previous))
            return gk_error_result(GK_ERR_INVAL);
        previous = offset;
    }

    uint8_t* states = (uint8_t*)calloc(num_glyphs, 1u);
    if (!states) return gk_error_result(GK_ERR_NOMEM);
    for (uint32_t glyph = 0; glyph < num_glyphs; glyph++) {
        if (!states[glyph]) {
            result = gk_ttf_validate_glyph(data, &tables, num_glyphs,
                                           long_loca, glyph, states, 0);
            if (result < 0) break;
        }
    }
    free(states);
    return result;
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
    state->checked = 0;
    state->data_size = data_size;
    state->cache_key = __sync_add_and_fetch(&gk_ttf_next_cache_key, 1u);
    return 0;
}

int32_t gk_ttf_init(gk_ttf_font_t* font, const void* data, size_t data_size) {
    return gk_ttf_init_index(font, data, data_size, 0);
}

int32_t gk_ttf_init_index_checked(gk_ttf_font_t* font, const void* data,
                                  size_t data_size, uint32_t font_index) {
    int32_t valid = gk_ttf_validate(data, data_size, font_index);
    if (valid < 0) return valid;
    if (!font) return gk_error_result(GK_ERR_INVAL);
    memset(font->opaque, 0, sizeof(font->opaque));
    uint32_t fontstart = 0;
    int32_t result = gk_ttf_resolve_font_offset((const uint8_t*)data,
                                                data_size, font_index,
                                                &fontstart);
    if (result < 0) return result;
    gk_ttf_state_t* state = gk_ttf_state(font);
    if (!stbtt_InitFont(&state->info, (const unsigned char*)data,
                        (int)fontstart))
        return gk_error_result(GK_ERR_INVAL);
    state->info.kern = 0;
    state->info.gpos = 0;
    state->info.svg = 0;
    state->magic = GK_TTF_MAGIC;
    state->font_index = font_index;
    state->checked = 1;
    state->data_size = data_size;
    state->cache_key = __sync_add_and_fetch(&gk_ttf_next_cache_key, 1u);
    return 0;
}

int32_t gk_ttf_init_checked(gk_ttf_font_t* font, const void* data,
                            size_t data_size) {
    return gk_ttf_init_index_checked(font, data, data_size, 0);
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

// stb_truetype trusts cmap glyph IDs when reading hmtx metrics. A malformed
// font can legally pass the table-structure checks while mapping characters
// beyond numGlyphs, so every cmap result is range-checked before use. Zero
// remains both "missing" and the .notdef glyph, matching TrueType semantics.
static int gk_ttf_cmap_glyph(const stbtt_fontinfo* info, uint32_t codepoint) {
    if (!info || codepoint > 0x10FFFFu) return 0;
    int glyph = stbtt_FindGlyphIndex(info, (int)codepoint);
    if (glyph <= 0 || glyph >= info->numGlyphs) return 0;
    return glyph;
}

static int gk_ttf_lookup_glyph(const stbtt_fontinfo* info, uint32_t codepoint) {
    int glyph = gk_ttf_cmap_glyph(info, codepoint);
    if (glyph) return glyph;
    int replacement = gk_ttf_cmap_glyph(info, 0xFFFD);
    if (replacement) return replacement;
    int question = gk_ttf_cmap_glyph(info, '?');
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
    if (glyph < 0 || glyph >= info->numGlyphs) glyph = 0;
    stbtt_GetGlyphHMetrics(info, glyph, &advance, &bearing);
    *advance_out = (float)advance * scale;
    return advance;
}

static int gk_ttf_glyph_center(const stbtt_fontinfo* info, int glyph,
                               float scale, float* center_out) {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    if (glyph < 0 || glyph >= info->numGlyphs) glyph = 0;
    if (!stbtt_GetGlyphBox(info, glyph, &x0, &y0, &x1, &y1) || x1 <= x0)
        return 0;
    *center_out = (float)(x0 + x1) * 0.5f * scale;
    return 1;
}


#define GK_TTF_MAX_TEXT_BYTES 262144u
#define GK_TTF_MAX_FONT_CHAIN 16u
#define GK_TTF_GSUB_FEATURE_COUNT 7u
#define GK_TTF_GSUB_LOOKUP_MAX 8u
#define GK_TTF_MAX_LIGATURE_COMPONENTS 8u

#define GK_TTF_FEATURE_ISOL 0u
#define GK_TTF_FEATURE_INIT 1u
#define GK_TTF_FEATURE_MEDI 2u
#define GK_TTF_FEATURE_FINA 3u
#define GK_TTF_FEATURE_RLIG 4u
#define GK_TTF_FEATURE_LIGA 5u
#define GK_TTF_FEATURE_CLIG 6u

#define GK_TTF_ITEM_RTL      0x0001u
#define GK_TTF_ITEM_LTR      0x0002u
#define GK_TTF_ITEM_DIGIT    0x0004u
#define GK_TTF_ITEM_MARK     0x0008u
#define GK_TTF_ITEM_CONTROL  0x0010u
#define GK_TTF_ITEM_SKIP     0x0020u
#define GK_TTF_ITEM_CONSUMED 0x0040u
#define GK_TTF_ITEM_FORMAT   0x0080u

typedef struct {
    const uint8_t* data;
    size_t size;
} gk_ttf_blob_t;

typedef struct {
    uint32_t cp;
    uint32_t font_index;
    uint32_t flags;
    int glyph;
} gk_ttf_shape_item_t;

#define GK_TTF_LAYOUT_CACHE_ENTRIES 4u
#define GK_TTF_LAYOUT_CACHE_MAX_BYTES 1024u

typedef struct {
    uint32_t used;
    uint32_t use;
    uint32_t font_count;
    uint32_t item_count;
    size_t text_length;
    uint32_t font_keys[GK_TTF_MAX_FONT_CHAIN];
    char* text;
    gk_ttf_shape_item_t* items;
} gk_ttf_layout_cache_entry_t;

static gk_ttf_layout_cache_entry_t
    gk_ttf_layout_cache[GK_TTF_LAYOUT_CACHE_ENTRIES];
static uint32_t gk_ttf_layout_cache_clock;

static void gk_ttf_layout_cache_clear_locked(void) {
    for (uint32_t i = 0; i < GK_TTF_LAYOUT_CACHE_ENTRIES; i++) {
        free(gk_ttf_layout_cache[i].text);
        free(gk_ttf_layout_cache[i].items);
        memset(&gk_ttf_layout_cache[i], 0, sizeof(gk_ttf_layout_cache[i]));
    }
    gk_ttf_layout_cache_clock = 0;
}

static int gk_ttf_layout_cache_keys_match(
        const gk_ttf_layout_cache_entry_t* entry,
        const gk_ttf_font_t* fonts, uint32_t font_count) {
    if (entry->font_count != font_count) return 0;
    for (uint32_t i = 0; i < font_count; i++) {
        const gk_ttf_state_t* state = gk_ttf_const_state(&fonts[i]);
        if (entry->font_keys[i] != state->cache_key) return 0;
    }
    return 1;
}

static int gk_ttf_layout_cache_lookup(const gk_ttf_font_t* fonts,
                                      uint32_t font_count,
                                      const char* text,
                                      size_t text_length,
                                      gk_ttf_shape_item_t* output,
                                      uint32_t* count_out) {
    if (!text_length || text_length > GK_TTF_LAYOUT_CACHE_MAX_BYTES)
        return 0;
    int found = 0;
    gk_ttf_lock();
    for (uint32_t i = 0; i < GK_TTF_LAYOUT_CACHE_ENTRIES; i++) {
        gk_ttf_layout_cache_entry_t* entry = &gk_ttf_layout_cache[i];
        if (!entry->used || entry->text_length != text_length ||
            !gk_ttf_layout_cache_keys_match(entry, fonts, font_count) ||
            memcmp(entry->text, text, text_length) != 0)
            continue;
        memcpy(output, entry->items,
               (size_t)entry->item_count * sizeof(gk_ttf_shape_item_t));
        *count_out = entry->item_count;
        entry->use = ++gk_ttf_layout_cache_clock;
        found = 1;
        break;
    }
    gk_ttf_unlock();
    return found;
}

static void gk_ttf_layout_cache_store(const gk_ttf_font_t* fonts,
                                      uint32_t font_count,
                                      const char* text,
                                      size_t text_length,
                                      const gk_ttf_shape_item_t* items,
                                      uint32_t item_count) {
    if (!text_length || text_length > GK_TTF_LAYOUT_CACHE_MAX_BYTES)
        return;
    char* text_copy = (char*)malloc(text_length);
    gk_ttf_shape_item_t* item_copy = (gk_ttf_shape_item_t*)malloc(
        (size_t)item_count * sizeof(gk_ttf_shape_item_t));
    if (!text_copy || !item_copy) {
        free(text_copy);
        free(item_copy);
        return;
    }
    memcpy(text_copy, text, text_length);
    memcpy(item_copy, items, (size_t)item_count * sizeof(gk_ttf_shape_item_t));

    char* old_text = 0;
    gk_ttf_shape_item_t* old_items = 0;
    gk_ttf_lock();
    uint32_t victim = 0;
    uint32_t oldest_use = UINT32_MAX;
    int empty = -1;
    for (uint32_t i = 0; i < GK_TTF_LAYOUT_CACHE_ENTRIES; i++) {
        if (!gk_ttf_layout_cache[i].used) {
            if (empty < 0) empty = (int)i;
        } else if (gk_ttf_layout_cache[i].use < oldest_use) {
            oldest_use = gk_ttf_layout_cache[i].use;
            victim = i;
        }
    }
    if (empty >= 0) victim = (uint32_t)empty;
    gk_ttf_layout_cache_entry_t* entry = &gk_ttf_layout_cache[victim];
    old_text = entry->text;
    old_items = entry->items;
    entry->font_count = font_count;
    for (uint32_t i = 0; i < font_count; i++) {
        const gk_ttf_state_t* state = gk_ttf_const_state(&fonts[i]);
        entry->font_keys[i] = state->cache_key;
    }
    entry->text_length = text_length;
    entry->item_count = item_count;
    entry->text = text_copy;
    entry->items = item_copy;
    entry->use = ++gk_ttf_layout_cache_clock;
    entry->used = 1;
    gk_ttf_unlock();
    free(old_text);
    free(old_items);
}

typedef struct {
    gk_ttf_blob_t gsub;
    int has_gsub;
    uint32_t num_glyphs;
    uint16_t lookups[GK_TTF_GSUB_FEATURE_COUNT][GK_TTF_GSUB_LOOKUP_MAX];
    uint32_t lookup_counts[GK_TTF_GSUB_FEATURE_COUNT];
} gk_ttf_shape_font_t;

static int gk_ttf_blob_u16(gk_ttf_blob_t blob, size_t position,
                           uint16_t* value) {
    if (!gk_ttf_range_ok(position, 2u, blob.size)) return 0;
    *value = gk_ttf_be16(blob.data + position);
    return 1;
}

static int gk_ttf_blob_s16(gk_ttf_blob_t blob, size_t position,
                           int16_t* value) {
    uint16_t bits = 0;
    if (!gk_ttf_blob_u16(blob, position, &bits)) return 0;
    *value = (int16_t)bits;
    return 1;
}

static int gk_ttf_blob_u32(gk_ttf_blob_t blob, size_t position,
                           uint32_t* value) {
    if (!gk_ttf_range_ok(position, 4u, blob.size)) return 0;
    *value = gk_ttf_be32(blob.data + position);
    return 1;
}

static int gk_ttf_table_view(const gk_ttf_state_t* state, uint32_t wanted,
                             gk_ttf_blob_t* out) {
    if (!state || !state->info.data || !out) return 0;
    const uint8_t* data = state->info.data;
    size_t size = state->data_size;
    size_t fontstart = (size_t)(uint32_t)state->info.fontstart;
    if (!gk_ttf_range_ok(fontstart, 12u, size)) return 0;
    uint32_t count = gk_ttf_be16(data + fontstart + 4u);
    if (count > GK_TTF_MAX_TABLES ||
        !gk_ttf_range_ok(fontstart + 12u, (size_t)count * 16u, size))
        return 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* record = data + fontstart + 12u + (size_t)i * 16u;
        uint32_t tag = gk_ttf_be32(record);
        uint32_t offset = gk_ttf_be32(record + 8);
        uint32_t length = gk_ttf_be32(record + 12);
        if (tag == wanted && gk_ttf_range_ok(offset, length, size)) {
            out->data = data + offset;
            out->size = length;
            return 1;
        }
    }
    return 0;
}

static uint32_t gk_ttf_feature_tag(uint32_t feature) {
    switch (feature) {
        case GK_TTF_FEATURE_ISOL: return gk_ttf_tag("isol");
        case GK_TTF_FEATURE_INIT: return gk_ttf_tag("init");
        case GK_TTF_FEATURE_MEDI: return gk_ttf_tag("medi");
        case GK_TTF_FEATURE_FINA: return gk_ttf_tag("fina");
        case GK_TTF_FEATURE_RLIG: return gk_ttf_tag("rlig");
        case GK_TTF_FEATURE_LIGA: return gk_ttf_tag("liga");
        default: return gk_ttf_tag("clig");
    }
}

static int gk_ttf_lookup_present(const uint16_t* lookups, uint32_t count,
                                 uint16_t lookup) {
    for (uint32_t i = 0; i < count; i++)
        if (lookups[i] == lookup) return 1;
    return 0;
}

static uint32_t gk_ttf_gsub_feature_lookups(gk_ttf_blob_t gsub,
                                            uint32_t feature_tag,
                                            uint16_t* lookups,
                                            uint32_t capacity) {
    uint16_t feature_offset = 0, lookup_list_offset = 0, count = 0;
    if (!gk_ttf_blob_u16(gsub, 6u, &feature_offset) ||
        !gk_ttf_blob_u16(gsub, 8u, &lookup_list_offset) ||
        !gk_ttf_blob_u16(gsub, feature_offset, &count))
        return 0;
    (void)lookup_list_offset;
    uint32_t result = 0;
    for (uint32_t i = 0; i < count; i++) {
        size_t record = (size_t)feature_offset + 2u + (size_t)i * 6u;
        uint32_t tag = 0;
        uint16_t offset = 0, lookup_count = 0;
        if (!gk_ttf_blob_u32(gsub, record, &tag) ||
            !gk_ttf_blob_u16(gsub, record + 4u, &offset))
            return result;
        if (tag != feature_tag) continue;
        size_t feature = (size_t)feature_offset + offset;
        if (!gk_ttf_blob_u16(gsub, feature + 2u, &lookup_count))
            return result;
        for (uint32_t j = 0; j < lookup_count; j++) {
            uint16_t lookup = 0;
            if (!gk_ttf_blob_u16(gsub, feature + 4u + (size_t)j * 2u,
                                 &lookup))
                return result;
            if (!gk_ttf_lookup_present(lookups, result, lookup) &&
                result < capacity)
                lookups[result++] = lookup;
        }
    }
    return result;
}

static int gk_ttf_gsub_lookup_header(gk_ttf_blob_t gsub, uint16_t lookup_index,
                                     size_t* lookup_position,
                                     uint16_t* lookup_type,
                                     uint16_t* lookup_flags,
                                     uint16_t* subtable_count) {
    uint16_t list_offset = 0, count = 0, offset = 0;
    if (!gk_ttf_blob_u16(gsub, 8u, &list_offset) ||
        !gk_ttf_blob_u16(gsub, list_offset, &count) ||
        lookup_index >= count)
        return 0;
    size_t record = (size_t)list_offset + 2u + (size_t)lookup_index * 2u;
    if (!gk_ttf_blob_u16(gsub, record, &offset)) return 0;
    size_t position = (size_t)list_offset + offset;
    if (!gk_ttf_blob_u16(gsub, position, lookup_type) ||
        !gk_ttf_blob_u16(gsub, position + 2u, lookup_flags) ||
        !gk_ttf_blob_u16(gsub, position + 4u, subtable_count))
        return 0;
    *lookup_position = position;
    return 1;
}

static int gk_ttf_coverage_index(gk_ttf_blob_t gsub, size_t coverage,
                                 uint32_t glyph, uint32_t* index_out) {
    uint16_t format = 0, count = 0;
    if (!gk_ttf_blob_u16(gsub, coverage, &format) ||
        !gk_ttf_blob_u16(gsub, coverage + 2u, &count))
        return 0;
    if (format == 1) {
        for (uint32_t i = 0; i < count; i++) {
            uint16_t covered = 0;
            if (!gk_ttf_blob_u16(gsub, coverage + 4u + (size_t)i * 2u,
                                 &covered))
                return 0;
            if (covered == glyph) {
                *index_out = i;
                return 1;
            }
        }
        return 0;
    }
    if (format == 2) {
        for (uint32_t i = 0; i < count; i++) {
            size_t record = coverage + 4u + (size_t)i * 6u;
            uint16_t first = 0, last = 0, first_index = 0;
            if (!gk_ttf_blob_u16(gsub, record, &first) ||
                !gk_ttf_blob_u16(gsub, record + 2u, &last) ||
                !gk_ttf_blob_u16(gsub, record + 4u, &first_index))
                return 0;
            if (glyph >= first && glyph <= last) {
                *index_out = (uint32_t)first_index + glyph - first;
                return 1;
            }
        }
    }
    return 0;
}

static int gk_ttf_gsub_single_substitute(
        const gk_ttf_shape_font_t* shape, uint32_t feature,
        uint32_t glyph, uint32_t* substitution) {
    if (!shape->has_gsub || feature >= GK_TTF_GSUB_FEATURE_COUNT)
        return 0;
    gk_ttf_blob_t gsub = shape->gsub;
    uint32_t lookup_count = shape->lookup_counts[feature];
    for (uint32_t li = 0; li < lookup_count; li++) {
        size_t lookup = 0;
        uint16_t type = 0, flags = 0, subtable_count = 0;
        if (!gk_ttf_gsub_lookup_header(gsub, shape->lookups[feature][li],
                                       &lookup, &type, &flags,
                                       &subtable_count) || type != 1)
            continue;
        (void)flags;
        for (uint32_t si = 0; si < subtable_count; si++) {
            uint16_t sub_offset = 0, format = 0, coverage_offset = 0;
            size_t offset_position = lookup + 6u + (size_t)si * 2u;
            if (!gk_ttf_blob_u16(gsub, offset_position, &sub_offset))
                continue;
            size_t subtable = lookup + sub_offset;
            if (!gk_ttf_blob_u16(gsub, subtable, &format) ||
                !gk_ttf_blob_u16(gsub, subtable + 2u, &coverage_offset))
                continue;
            uint32_t coverage_index = 0;
            if (!gk_ttf_coverage_index(gsub, subtable + coverage_offset,
                                       glyph, &coverage_index))
                continue;
            if (format == 1) {
                int16_t delta = 0;
                if (!gk_ttf_blob_s16(gsub, subtable + 4u, &delta)) continue;
                uint32_t result = (uint32_t)((int32_t)glyph + delta) & 0xffffu;
                if (result < shape->num_glyphs) {
                    *substitution = result;
                    return 1;
                }
            } else if (format == 2) {
                uint16_t glyph_count = 0, substitute = 0;
                if (!gk_ttf_blob_u16(gsub, subtable + 4u, &glyph_count) ||
                    coverage_index >= glyph_count)
                    continue;
                if (gk_ttf_blob_u16(gsub, subtable + 6u +
                                    (size_t)coverage_index * 2u,
                                    &substitute) &&
                    substitute < shape->num_glyphs) {
                    *substitution = substitute;
                    return 1;
                }
            }
        }
    }
    return 0;
}

static int gk_ttf_gsub_ligature_match(
        const gk_ttf_shape_font_t* shape, uint32_t feature,
        const gk_ttf_shape_item_t* items, uint32_t start, uint32_t end,
        uint32_t position, uint32_t font_index,
        uint32_t* ligature_glyph, uint32_t* ligature_length) {
    if (!shape->has_gsub || feature >= GK_TTF_GSUB_FEATURE_COUNT)
        return 0;
    (void)start;
    gk_ttf_blob_t gsub = shape->gsub;
    uint32_t best_length = 0, best_glyph = 0;
    uint32_t lookup_count = shape->lookup_counts[feature];
    for (uint32_t li = 0; li < lookup_count; li++) {
        size_t lookup = 0;
        uint16_t type = 0, flags = 0, subtable_count = 0;
        if (!gk_ttf_gsub_lookup_header(gsub, shape->lookups[feature][li],
                                       &lookup, &type, &flags,
                                       &subtable_count) || type != 4)
            continue;
        (void)flags;
        for (uint32_t si = 0; si < subtable_count; si++) {
            uint16_t sub_offset = 0, format = 0, coverage_offset = 0;
            uint16_t set_count = 0;
            size_t offset_position = lookup + 6u + (size_t)si * 2u;
            if (!gk_ttf_blob_u16(gsub, offset_position, &sub_offset))
                continue;
            size_t subtable = lookup + sub_offset;
            if (!gk_ttf_blob_u16(gsub, subtable, &format) || format != 1 ||
                !gk_ttf_blob_u16(gsub, subtable + 2u, &coverage_offset) ||
                !gk_ttf_blob_u16(gsub, subtable + 4u, &set_count))
                continue;
            uint32_t coverage_index = 0;
            if (!gk_ttf_coverage_index(gsub, subtable + coverage_offset,
                                       (uint32_t)items[position].glyph,
                                       &coverage_index) ||
                coverage_index >= set_count)
                continue;
            uint16_t set_offset = 0;
            if (!gk_ttf_blob_u16(gsub, subtable + 6u +
                                 (size_t)coverage_index * 2u, &set_offset))
                continue;
            size_t set = subtable + set_offset;
            uint16_t ligature_count = 0;
            if (!gk_ttf_blob_u16(gsub, set, &ligature_count)) continue;
            for (uint32_t lig = 0; lig < ligature_count; lig++) {
                uint16_t ligature_offset = 0, glyph = 0, components = 0;
                if (!gk_ttf_blob_u16(gsub, set + 2u + (size_t)lig * 2u,
                                     &ligature_offset))
                    continue;
                size_t entry = set + ligature_offset;
                if (!gk_ttf_blob_u16(gsub, entry, &glyph) ||
                    !gk_ttf_blob_u16(gsub, entry + 2u, &components) ||
                    !components || components > GK_TTF_MAX_LIGATURE_COMPONENTS ||
                    position + components > end)
                    continue;
                uint32_t match = 1;
                for (uint32_t component = 1; component < components;
                     component++) {
                    uint16_t wanted = 0;
                    if (!gk_ttf_blob_u16(gsub, entry + 4u +
                                         (size_t)(component - 1u) * 2u,
                                         &wanted) ||
                        items[position + component].font_index != font_index ||
                        (uint32_t)items[position + component].glyph != wanted ||
                        (items[position + component].flags &
                         GK_TTF_ITEM_CONSUMED)) {
                        match = 0;
                        break;
                    }
                }
                if (match && components > best_length &&
                    glyph < shape->num_glyphs) {
                    best_length = components;
                    best_glyph = glyph;
                }
            }
        }
    }
    if (!best_length) return 0;
    *ligature_glyph = best_glyph;
    *ligature_length = best_length;
    return 1;
}

static void gk_ttf_shape_context_init(const gk_ttf_state_t* state,
                                      gk_ttf_shape_font_t* shape) {
    memset(shape, 0, sizeof(*shape));
    shape->num_glyphs = (uint32_t)state->info.numGlyphs;
    shape->has_gsub = gk_ttf_table_view(state, gk_ttf_tag("GSUB"),
                                        &shape->gsub);
    if (!shape->has_gsub) return;
    for (uint32_t feature = 0; feature < GK_TTF_GSUB_FEATURE_COUNT;
         feature++) {
        shape->lookup_counts[feature] = gk_ttf_gsub_feature_lookups(
            shape->gsub, gk_ttf_feature_tag(feature),
            shape->lookups[feature], GK_TTF_GSUB_LOOKUP_MAX);
    }
}

static int gk_ttf_is_rtl_codepoint(uint32_t cp) {
    return (cp >= 0x0590u && cp <= 0x07ffu) ||
           (cp >= 0xfb1du && cp <= 0xfb4fu) ||
           (cp >= 0xfb50u && cp <= 0xfdffu) ||
           (cp >= 0xfe70u && cp <= 0xfeffu) ||
           (cp >= 0x10800u && cp <= 0x10fffu);
}

static int gk_ttf_is_digit_codepoint(uint32_t cp) {
    return (cp >= '0' && cp <= '9') ||
           (cp >= 0x0660u && cp <= 0x0669u) ||
           (cp >= 0x06f0u && cp <= 0x06f9u);
}

static int gk_ttf_is_mark_codepoint(uint32_t cp) {
    return (cp >= 0x0300u && cp <= 0x036fu) ||
           (cp >= 0x0483u && cp <= 0x0489u) ||
           (cp >= 0x0591u && cp <= 0x05c7u) ||
           (cp >= 0x0610u && cp <= 0x061au) ||
           (cp >= 0x064bu && cp <= 0x065fu) ||
           cp == 0x0670u ||
           (cp >= 0x06d6u && cp <= 0x06edu) ||
           (cp >= 0xfe20u && cp <= 0xfe2fu);
}

static int gk_ttf_is_ltr_codepoint(uint32_t cp) {
    return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
           (cp >= 0x00c0u && cp <= 0x024fu) ||
           (cp >= 0x0370u && cp <= 0x052fu) ||
           (cp >= 0x1e00u && cp <= 0x1effu);
}

static int gk_ttf_is_invisible_format(uint32_t cp) {
    return (cp >= 0xfe00u && cp <= 0xfe0fu) ||
           cp == 0x200cu || cp == 0x200du;
}

#define GK_TTF_JOIN_NONE 0u
#define GK_TTF_JOIN_TRANSPARENT 1u
#define GK_TTF_JOIN_RIGHT 2u
#define GK_TTF_JOIN_DUAL 3u
#define GK_TTF_JOIN_CAUSE 4u

/* Joining tables are derived from the Unicode ArabicShaping.txt data file.
   Copyright (c) Unicode, Inc. See https://www.unicode.org/license.txt. */
static const uint8_t gk_ttf_joining_06xx[256] = {
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    3,0,2,2,2,2,3,2,3,2,3,3,3,3,3,2,
    2,2,2,3,3,3,3,3,3,3,3,3,3,3,3,3,
    4,3,3,3,3,3,3,3,2,3,3,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,3,3,
    0,2,2,2,0,2,2,2,3,3,3,3,3,3,3,3,
    3,3,3,3,3,3,3,3,2,2,2,2,2,2,2,2,
    2,2,2,2,2,2,2,2,2,2,3,3,3,3,3,3,
    3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,
    3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,
    2,3,3,2,2,2,2,2,2,2,2,2,3,2,3,2,
    3,3,2,2,0,2,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,2,2,
    0,0,0,0,0,0,0,0,0,0,3,3,3,0,0,3,
};

static const uint8_t gk_ttf_joining_07xx[48] = {
    3,3,3,3,3,3,3,3,3,2,2,2,3,3,3,3,
    3,3,3,3,3,3,3,3,3,3,3,2,2,3,3,3,
    3,2,3,2,2,3,3,3,2,2,3,3,3,3,3,3,
};

static const uint8_t gk_ttf_joining_08xx[144] = {
    2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,
    2,2,2,4,4,4,3,0,0,3,3,3,3,3,2,3,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    3,3,3,3,3,3,3,3,3,3,2,2,2,0,2,3,
    3,2,2,3,3,3,3,3,3,2,3,3,3,3,3,3,
    3,3,3,3,3,3,3,3,3,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
};

static uint32_t gk_ttf_arabic_joining(uint32_t cp) {
    if (cp == 0x200du) return GK_TTF_JOIN_CAUSE;
    if (gk_ttf_is_mark_codepoint(cp)) return GK_TTF_JOIN_TRANSPARENT;
    if (cp >= 0x0600u && cp <= 0x06ffu)
        return gk_ttf_joining_06xx[cp - 0x0600u];
    if (cp >= 0x0750u && cp <= 0x077fu)
        return gk_ttf_joining_07xx[cp - 0x0750u];
    if (cp >= 0x0870u && cp <= 0x08ffu)
        return gk_ttf_joining_08xx[cp - 0x0870u];
    return GK_TTF_JOIN_NONE;
}


static int gk_ttf_joins_forward(uint32_t joining) {
    return joining == GK_TTF_JOIN_DUAL || joining == GK_TTF_JOIN_CAUSE;
}

static int gk_ttf_joins_backward(uint32_t joining) {
    return joining == GK_TTF_JOIN_DUAL || joining == GK_TTF_JOIN_RIGHT ||
           joining == GK_TTF_JOIN_CAUSE;
}

static void gk_ttf_apply_arabic_forms(gk_ttf_shape_item_t* items,
                                      uint32_t count,
                                      const gk_ttf_font_t* fonts,
                                      const gk_ttf_shape_font_t* shapes) {
    (void)fonts;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t cp = items[i].cp;
        uint32_t joining = gk_ttf_arabic_joining(cp);
        if (joining != GK_TTF_JOIN_DUAL && joining != GK_TTF_JOIN_RIGHT)
            continue;
        int previous_connects = 0;
        for (uint32_t j = i; j-- > 0;) {
            if (items[j].cp == 0x200cu) break;
            uint32_t other = gk_ttf_arabic_joining(items[j].cp);
            if (other == GK_TTF_JOIN_TRANSPARENT)
                continue;
            previous_connects = gk_ttf_joins_forward(other);
            break;
        }
        int next_connects = 0;
        for (uint32_t j = i + 1u; j < count; j++) {
            if (items[j].cp == 0x200cu) break;
            uint32_t other = gk_ttf_arabic_joining(items[j].cp);
            if (other == GK_TTF_JOIN_TRANSPARENT)
                continue;
            next_connects = gk_ttf_joins_backward(other);
            break;
        }

        uint32_t feature = GK_TTF_FEATURE_ISOL;
        if (joining == GK_TTF_JOIN_DUAL) {
            if (previous_connects && next_connects)
                feature = GK_TTF_FEATURE_MEDI;
            else if (previous_connects)
                feature = GK_TTF_FEATURE_FINA;
            else if (next_connects)
                feature = GK_TTF_FEATURE_INIT;
        } else if (previous_connects) {
            feature = GK_TTF_FEATURE_FINA;
        }
        uint32_t substitution = 0;
        uint32_t font_index = items[i].font_index;
        if (font_index < GK_TTF_MAX_FONT_CHAIN &&
            gk_ttf_gsub_single_substitute(&shapes[font_index], feature,
                                          (uint32_t)items[i].glyph,
                                          &substitution) &&
            substitution < shapes[font_index].num_glyphs) {
            items[i].glyph = (int)substitution;
        }
    }
}

static void gk_ttf_apply_gsub_ligatures(
        gk_ttf_shape_item_t* items, uint32_t count,
        const gk_ttf_shape_font_t* shapes) {
    static const uint32_t features[] = {
        GK_TTF_FEATURE_RLIG, GK_TTF_FEATURE_LIGA, GK_TTF_FEATURE_CLIG
    };
    for (uint32_t fi = 0; fi < sizeof(features) / sizeof(features[0]); fi++) {
        uint32_t feature = features[fi];
        for (uint32_t position = 0; position < count; position++) {
            if (items[position].flags & GK_TTF_ITEM_CONSUMED) continue;
            uint32_t font_index = items[position].font_index;
            if (font_index >= GK_TTF_MAX_FONT_CHAIN) continue;
            uint32_t glyph = 0, length = 0;
            if (!gk_ttf_gsub_ligature_match(&shapes[font_index], feature,
                                            items, 0, count, position,
                                            font_index, &glyph, &length))
                continue;
            items[position].glyph = (int)glyph;
            for (uint32_t consumed = 1; consumed < length; consumed++)
                items[position + consumed].flags |= GK_TTF_ITEM_CONSUMED;
        }
    }
}

static void gk_ttf_apply_unicode_ligatures(gk_ttf_shape_item_t* items,
                                           uint32_t count,
                                           const gk_ttf_font_t* fonts) {
    for (uint32_t i = 0; i < count; i++) {
        if ((items[i].flags & GK_TTF_ITEM_CONSUMED) || items[i].cp != 'f')
            continue;
        uint32_t length = 0, ligature_cp = 0;
        if (i + 2u < count && items[i + 1u].cp == 'f' &&
            items[i + 2u].cp == 'i' &&
            items[i + 1u].font_index == items[i].font_index &&
            items[i + 2u].font_index == items[i].font_index) {
            length = 3;
            ligature_cp = 0xfb03u;
        } else if (i + 2u < count && items[i + 1u].cp == 'f' &&
                   items[i + 2u].cp == 'l' &&
                   items[i + 1u].font_index == items[i].font_index &&
                   items[i + 2u].font_index == items[i].font_index) {
            length = 3;
            ligature_cp = 0xfb04u;
        } else if (i + 1u < count && items[i + 1u].cp == 'f' &&
                   items[i + 1u].font_index == items[i].font_index) {
            length = 2;
            ligature_cp = 0xfb00u;
        } else if (i + 1u < count && items[i + 1u].cp == 'i' &&
                   items[i + 1u].font_index == items[i].font_index) {
            length = 2;
            ligature_cp = 0xfb01u;
        } else if (i + 1u < count && items[i + 1u].cp == 'l' &&
                   items[i + 1u].font_index == items[i].font_index) {
            length = 2;
            ligature_cp = 0xfb02u;
        }
        if (!length) continue;
        const gk_ttf_state_t* state = gk_ttf_const_state(
            &fonts[items[i].font_index]);
        int glyph = gk_ttf_cmap_glyph(&state->info, ligature_cp);
        if (!glyph) continue;
        items[i].glyph = glyph;
        items[i].cp = ligature_cp;
        for (uint32_t j = 1; j < length; j++)
            items[i + j].flags |= GK_TTF_ITEM_CONSUMED;
    }
}

static uint32_t gk_ttf_item_flags(uint32_t cp) {
    uint32_t flags = 0;
    if (gk_ttf_is_rtl_codepoint(cp) || cp == 0x200fu) flags |= GK_TTF_ITEM_RTL;
    if (gk_ttf_is_ltr_codepoint(cp) || cp == 0x200eu) flags |= GK_TTF_ITEM_LTR;
    if (cp == 0x200eu || cp == 0x200fu) flags |= GK_TTF_ITEM_FORMAT;
    if (gk_ttf_is_digit_codepoint(cp)) flags |= GK_TTF_ITEM_DIGIT;
    if (gk_ttf_is_mark_codepoint(cp)) flags |= GK_TTF_ITEM_MARK;
    if (gk_ttf_is_invisible_format(cp)) flags |= GK_TTF_ITEM_SKIP;
    return flags;
}

static uint32_t gk_ttf_compact_items(gk_ttf_shape_item_t* items,
                                     uint32_t count) {
    uint32_t write = 0;
    for (uint32_t read = 0; read < count; read++) {
        if (items[read].flags & (GK_TTF_ITEM_CONSUMED | GK_TTF_ITEM_SKIP))
            continue;
        if (write != read) items[write] = items[read];
        write++;
    }
    return write;
}

static uint32_t gk_ttf_shape_segment(const uint32_t* codepoints,
                                     uint32_t count,
                                     const gk_ttf_font_t* fonts,
                                     uint32_t font_count,
                                     const gk_ttf_shape_font_t* shapes,
                                     gk_ttf_shape_item_t* output) {
    for (uint32_t i = 0; i < count; i++) {
        uint32_t cp = codepoints[i];
        uint32_t flags = gk_ttf_item_flags(cp);
        uint32_t font_index = 0;
        int glyph = 0;
        for (uint32_t candidate = 0; candidate < font_count; candidate++) {
            const gk_ttf_state_t* state = gk_ttf_const_state(&fonts[candidate]);
            glyph = gk_ttf_cmap_glyph(&state->info, cp);
            if (glyph) {
                font_index = candidate;
                break;
            }
        }
        if (!glyph) {
            font_index = 0;
            const gk_ttf_state_t* state = gk_ttf_const_state(&fonts[0]);
            if ((flags & (GK_TTF_ITEM_SKIP | GK_TTF_ITEM_FORMAT)) ||
                ((flags & GK_TTF_ITEM_MARK) && cp != '?')) {
                glyph = 0;
            } else {
                glyph = gk_ttf_lookup_glyph(&state->info, cp);
            }
        }
        output[i].cp = cp;
        output[i].font_index = font_index;
        output[i].flags = flags;
        output[i].glyph = glyph;
    }

    gk_ttf_apply_arabic_forms(output, count, fonts, shapes);
    gk_ttf_apply_gsub_ligatures(output, count, shapes);
    gk_ttf_apply_unicode_ligatures(output, count, fonts);
    return gk_ttf_compact_items(output, count);
}

static void gk_ttf_reverse_range(gk_ttf_shape_item_t* items,
                                 uint32_t start, uint32_t end) {
    while (start < end && start < end - 1u) {
        gk_ttf_shape_item_t temporary = items[start];
        items[start] = items[end - 1u];
        items[end - 1u] = temporary;
        start++;
        end--;
    }
}

static void gk_ttf_reverse_rtl_units(gk_ttf_shape_item_t* items,
                                     uint32_t start, uint32_t end,
                                     gk_ttf_shape_item_t* scratch,
                                     size_t* unit_starts) {
    if (end <= start + 1u) return;
    uint32_t unit_count = 0;
    uint32_t position = start;
    while (position < end) {
        unit_starts[unit_count++] = position;
        position++;
        while (position < end &&
               (items[position].flags & GK_TTF_ITEM_MARK))
            position++;
    }
    uint32_t out = 0;
    for (uint32_t unit = unit_count; unit-- > 0;) {
        uint32_t unit_start = (uint32_t)unit_starts[unit];
        uint32_t unit_end = unit + 1u < unit_count ?
                            (uint32_t)unit_starts[unit + 1u] : end;
        for (uint32_t i = unit_start; i < unit_end; i++)
            scratch[out++] = items[i];
    }
    for (uint32_t i = 0; i < out; i++)
        items[start + i] = scratch[i];

    for (uint32_t i = start; i < end; i++) {
        if (!(items[i].flags & GK_TTF_ITEM_DIGIT)) continue;
        uint32_t digit_end = i + 1u;
        while (digit_end < end &&
               (items[digit_end].flags & GK_TTF_ITEM_DIGIT))
            digit_end++;
        gk_ttf_reverse_range(items, i, digit_end);
        i = digit_end - 1u;
    }
}

static void gk_ttf_reorder_rtl(gk_ttf_shape_item_t* items, uint32_t count,
                               gk_ttf_shape_item_t* scratch,
                               size_t* unit_starts) {
    uint32_t segment = 0;
    for (uint32_t position = 0; position <= count; position++) {
        int boundary = position == count ||
                       (items[position].flags & GK_TTF_ITEM_CONTROL);
        if (!boundary) continue;
        uint32_t end = position;
        for (uint32_t i = segment; i < end; i++) {
            if (!(items[i].flags & GK_TTF_ITEM_RTL)) continue;
            uint32_t run_end = i + 1u;
            for (uint32_t j = i + 1u; j < end; j++) {
                if (items[j].flags & GK_TTF_ITEM_RTL) {
                    run_end = j + 1u;
                } else if (items[j].flags & GK_TTF_ITEM_LTR) {
                    break;
                }
            }
            gk_ttf_reverse_rtl_units(items, i, run_end, scratch, unit_starts);
            i = run_end - 1u;
        }
        segment = position + 1u;
    }
}

static int32_t gk_ttf_validate_chain(const gk_ttf_font_t* fonts,
                                     uint32_t font_count) {
    if (!fonts || !font_count || font_count > GK_TTF_MAX_FONT_CHAIN)
        return gk_error_result(GK_ERR_INVAL);
    for (uint32_t i = 0; i < font_count; i++)
        if (!gk_ttf_is_valid(&fonts[i])) return gk_error_result(GK_ERR_INVAL);
    return 0;
}

static int32_t gk_ttf_layout_text(const gk_ttf_font_t* fonts,
                                  uint32_t font_count,
                                  const char* text, size_t text_length,
                                  gk_ttf_shape_item_t** items_out,
                                  uint32_t* count_out) {
    *items_out = 0;
    *count_out = 0;
    int32_t valid = gk_ttf_validate_chain(fonts, font_count);
    if (valid < 0) return valid;
    if ((!text && text_length) || text_length > GK_TTF_MAX_TEXT_BYTES)
        return gk_error_result(GK_ERR_INVAL);
    if (!text_length) return 0;

    gk_ttf_shape_item_t* items =
        (gk_ttf_shape_item_t*)malloc(text_length * sizeof(gk_ttf_shape_item_t));
    if (!items) return gk_error_result(GK_ERR_NOMEM);
    uint32_t cached_count = 0;
    if (gk_ttf_layout_cache_lookup(fonts, font_count, text, text_length,
                                   items, &cached_count)) {
        *items_out = items;
        *count_out = cached_count;
        return 0;
    }

    uint32_t* codepoints = (uint32_t*)malloc(text_length * sizeof(uint32_t));
    gk_ttf_shape_item_t* scratch =
        (gk_ttf_shape_item_t*)malloc(text_length * sizeof(gk_ttf_shape_item_t));
    size_t* unit_starts = (size_t*)malloc(text_length * sizeof(size_t));
    if (!codepoints || !scratch || !unit_starts) {
        free(codepoints);
        free(items);
        free(scratch);
        free(unit_starts);
        return gk_error_result(GK_ERR_NOMEM);
    }

    const uint8_t* bytes = (const uint8_t*)text;
    size_t position = 0;
    uint32_t codepoint_count = 0;
    while (position < text_length) {
        uint32_t cp = gk_ttf_decode_text_char(bytes, text_length, &position);
        if (cp == '\r') continue;
        codepoints[codepoint_count++] = cp;
    }

    gk_ttf_shape_font_t shapes[GK_TTF_MAX_FONT_CHAIN];
    for (uint32_t i = 0; i < font_count; i++) {
        const gk_ttf_state_t* state = gk_ttf_const_state(&fonts[i]);
        gk_ttf_shape_context_init(state, &shapes[i]);
    }

    uint32_t output_count = 0;
    uint32_t segment_start = 0;
    for (uint32_t i = 0; i <= codepoint_count; i++) {
        int boundary = i == codepoint_count || codepoints[i] == '\n' ||
                       codepoints[i] == '\t';
        if (!boundary) continue;
        if (i > segment_start) {
            output_count += gk_ttf_shape_segment(
                codepoints + segment_start, i - segment_start,
                fonts, font_count, shapes, items + output_count);
        }
        if (i < codepoint_count) {
            items[output_count].cp = codepoints[i];
            items[output_count].font_index = 0;
            items[output_count].flags = GK_TTF_ITEM_CONTROL;
            items[output_count].glyph = 0;
            output_count++;
        }
        segment_start = i + 1u;
    }

    gk_ttf_reorder_rtl(items, output_count, scratch, unit_starts);
    uint32_t compacted = 0;
    for (uint32_t i = 0; i < output_count; i++) {
        if (items[i].flags & GK_TTF_ITEM_FORMAT) continue;
        if (compacted != i) items[compacted] = items[i];
        compacted++;
    }
    output_count = compacted;
    free(codepoints);
    free(scratch);
    free(unit_starts);
    gk_ttf_layout_cache_store(fonts, font_count, text, text_length,
                              items, output_count);
    *items_out = items;
    *count_out = output_count;
    return 0;
}

int32_t gk_ttf_measure_text_chain_utf8(const gk_ttf_font_t* fonts,
                                       uint32_t font_count,
                                       float pixel_height,
                                       const char* text, size_t text_length,
                                       uint32_t* width) {
    if (!width) return gk_error_result(GK_ERR_INVAL);
    *width = 0;
    if (!gk_ttf_height_valid(pixel_height))
        return gk_error_result(GK_ERR_INVAL);
    int32_t valid = gk_ttf_validate_chain(fonts, font_count);
    if (valid < 0) return valid;

    gk_ttf_shape_item_t* items = 0;
    uint32_t item_count = 0;
    int32_t result = gk_ttf_layout_text(fonts, font_count, text, text_length,
                                        &items, &item_count);
    if (result < 0) return result;

    float scales[GK_TTF_MAX_FONT_CHAIN];
    for (uint32_t i = 0; i < font_count; i++) {
        result = gk_ttf_vmetrics(&fonts[i], pixel_height, &scales[i], 0, 0, 0);
        if (result < 0) {
            free(items);
            return result;
        }
    }
    const gk_ttf_state_t* primary = gk_ttf_const_state(&fonts[0]);
    const stbtt_fontinfo* primary_info = &primary->info;
    int space_glyph = gk_ttf_cmap_glyph(primary_info, ' ');
    float space_advance = 0.0f;
    if (space_glyph)
        gk_ttf_advance(primary_info, space_glyph, scales[0], &space_advance);
    if (!(space_advance > 0.0f)) space_advance = pixel_height * 0.5f;

    float line_width = 0.0f, max_width = 0.0f;
    int previous_glyph = 0;
    uint32_t previous_font = UINT32_MAX;
    for (uint32_t i = 0; i < item_count; i++) {
        gk_ttf_shape_item_t* item = &items[i];
        if (item->flags & GK_TTF_ITEM_CONTROL) {
            if (item->cp == '\n') {
                if (line_width > max_width) max_width = line_width;
                line_width = 0.0f;
            } else if (item->cp == '\t') {
                line_width += space_advance * 4.0f;
            }
            previous_glyph = 0;
            previous_font = UINT32_MAX;
        } else {
            uint32_t font_index = item->font_index;
            const gk_ttf_state_t* state = gk_ttf_const_state(&fonts[font_index]);
            const stbtt_fontinfo* info = &state->info;
            float advance = 0.0f;
            gk_ttf_advance(info, item->glyph, scales[font_index], &advance);
            int zero_width_mark = (item->flags & GK_TTF_ITEM_MARK) &&
                                  !(advance > 0.0f);
            if (!zero_width_mark && previous_glyph &&
                previous_font == font_index) {
                line_width += (float)stbtt_GetGlyphKernAdvance(
                    info, previous_glyph, item->glyph) * scales[font_index];
            }
            line_width += advance;
            previous_glyph = item->glyph;
            previous_font = font_index;
        }
        if (!(line_width >= 0.0f) || line_width > GK_TTF_MAX_ADVANCE) {
            free(items);
            return gk_error_result(GK_ERR_RANGE);
        }
    }
    if (line_width > max_width) max_width = line_width;
    free(items);
    *width = (uint32_t)ceil((double)max_width);
    return 0;
}

int32_t gk_ttf_measure_text_utf8(const gk_ttf_font_t* font,
                                 float pixel_height,
                                 const char* text, size_t text_length,
                                 uint32_t* width) {
    return gk_ttf_measure_text_chain_utf8(font, font ? 1u : 0u,
                                          pixel_height, text, text_length,
                                          width);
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
    int x0 = left < 0 ? 0 : left;
    int y0 = top < 0 ? 0 : top;
    int x1 = left + width;
    int y1 = top + height;
    if (x1 > (int)canvas->width) x1 = (int)canvas->width;
    if (y1 > (int)canvas->height) y1 = (int)canvas->height;
    if (x0 >= x1 || y0 >= y1) return;

    uint32_t source_red = (foreground >> 16) & 255u;
    uint32_t source_green = (foreground >> 8) & 255u;
    uint32_t source_blue = foreground & 255u;
    for (int py = y0; py < y1; py++) {
        int source_row = py - top;
        const unsigned char* source =
            bitmap + (size_t)source_row * (size_t)width;
        uint32_t* destination =
            canvas->pixels + (size_t)py * canvas->stride;
        for (int px = x0; px < x1; px++) {
            uint32_t coverage = source[px - left];
            if (!coverage) continue;
            uint32_t alpha = (text_alpha * coverage + 127u) / 255u;
            if (alpha == 255u) {
                destination[px] = foreground;
                continue;
            }
            uint32_t inverse = 255u - alpha;
            uint32_t old = destination[px];
            uint32_t red = (source_red * alpha +
                            ((old >> 16) & 255u) * inverse + 127u) / 255u;
            uint32_t green = (source_green * alpha +
                              ((old >> 8) & 255u) * inverse + 127u) / 255u;
            uint32_t blue = (source_blue * alpha +
                             (old & 255u) * inverse + 127u) / 255u;
            destination[px] = (red << 16) | (green << 8) | blue;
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
    if (glyph < 0 || glyph >= info->numGlyphs) glyph = 0;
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

int32_t gk_canvas_draw_ttf_text_chain_utf8(
        gk_canvas_t* canvas, const gk_ttf_font_t* fonts, uint32_t font_count,
        int32_t x, int32_t y, float pixel_height,
        const char* text, size_t text_length, uint32_t color_argb) {
    if (!gk_canvas_is_valid(canvas) || !gk_ttf_height_valid(pixel_height))
        return gk_error_result(GK_ERR_INVAL);
    int32_t valid = gk_ttf_validate_chain(fonts, font_count);
    if (valid < 0) return valid;
    if (!text_length || !(color_argb >> 24)) return 0;

    gk_ttf_shape_item_t* items = 0;
    uint32_t item_count = 0;
    int32_t result = gk_ttf_layout_text(fonts, font_count, text, text_length,
                                        &items, &item_count);
    if (result < 0) return result;

    float scales[GK_TTF_MAX_FONT_CHAIN];
    for (uint32_t i = 0; i < font_count; i++) {
        result = gk_ttf_vmetrics(&fonts[i], pixel_height, &scales[i], 0, 0, 0);
        if (result < 0) {
            free(items);
            return result;
        }
    }

    const gk_ttf_state_t* primary = gk_ttf_const_state(&fonts[0]);
    const stbtt_fontinfo* primary_info = &primary->info;
    int ascent, descent, line_gap;
    stbtt_GetFontVMetrics(primary_info, &ascent, &descent, &line_gap);
    float scaled_ascent = (float)ascent * scales[0];
    float scaled_line = (float)(ascent - descent + line_gap) * scales[0];
    if (!(scaled_line >= 1.0f) || scaled_line > 4096.0f) {
        free(items);
        return gk_error_result(GK_ERR_RANGE);
    }
    int line_advance = (int)ceil((double)scaled_line);
    int baseline = y + (int)ceil((double)scaled_ascent);

    int space_glyph = gk_ttf_cmap_glyph(primary_info, ' ');
    float space_advance = 0.0f;
    if (space_glyph)
        gk_ttf_advance(primary_info, space_glyph, scales[0], &space_advance);
    if (!(space_advance > 0.0f)) space_advance = pixel_height * 0.5f;

    float xpos = (float)x;
    int32_t line_y_baseline = baseline;
    int previous_glyph = 0;
    uint32_t previous_font = UINT32_MAX;
    float cluster_center = 0.0f;
    int have_cluster_center = 0;
    uint32_t text_alpha = color_argb >> 24;
    uint32_t foreground = color_argb & 0x00FFFFFFu;

    for (uint32_t i = 0; i < item_count; i++) {
        gk_ttf_shape_item_t* item = &items[i];
        if (item->flags & GK_TTF_ITEM_CONTROL) {
            if (item->cp == '\n') {
                xpos = (float)x;
                if (line_y_baseline > INT32_MAX - line_advance) {
                    free(items);
                    return gk_error_result(GK_ERR_RANGE);
                }
                line_y_baseline += line_advance;
            } else if (item->cp == '\t') {
                xpos += space_advance * 4.0f;
            }
            previous_glyph = 0;
            previous_font = UINT32_MAX;
            have_cluster_center = 0;
            continue;
        }

        uint32_t font_index = item->font_index;
        const gk_ttf_state_t* state = gk_ttf_const_state(&fonts[font_index]);
        const stbtt_fontinfo* info = &state->info;
        float scale = scales[font_index];
        float advance = 0.0f;
        gk_ttf_advance(info, item->glyph, scale, &advance);
        int zero_width_mark = (item->flags & GK_TTF_ITEM_MARK) &&
                              !(advance > 0.0f);
        if (!zero_width_mark && previous_glyph &&
            previous_font == font_index && item->glyph) {
            xpos += (float)stbtt_GetGlyphKernAdvance(
                info, previous_glyph, item->glyph) * scale;
        }
        float glyph_origin = xpos;
        float draw_xpos = xpos;
        if (zero_width_mark && item->glyph && have_cluster_center) {
            float mark_center = 0.0f;
            if (gk_ttf_glyph_center(info, item->glyph, scale, &mark_center))
                draw_xpos = cluster_center - mark_center;
        }
        result = gk_ttf_draw_glyph(canvas, info, state->cache_key, item->glyph,
                                   scale, pixel_height, draw_xpos,
                                   line_y_baseline, foreground, text_alpha);
        if (result < 0) {
            free(items);
            return result;
        }
        xpos += advance;
        if (!(xpos >= -GK_TTF_MAX_ADVANCE) || xpos > GK_TTF_MAX_ADVANCE) {
            free(items);
            return gk_error_result(GK_ERR_RANGE);
        }
        if (!zero_width_mark) {
            float base_center = 0.0f;
            if (item->glyph &&
                gk_ttf_glyph_center(info, item->glyph, scale, &base_center)) {
                cluster_center = glyph_origin + base_center;
                have_cluster_center = 1;
            } else {
                have_cluster_center = 0;
            }
        }
        previous_glyph = item->glyph;
        previous_font = font_index;
    }
    free(items);
    return 0;
}

int32_t gk_canvas_draw_ttf_text_utf8(gk_canvas_t* canvas,
                                     const gk_ttf_font_t* font,
                                     int32_t x, int32_t y,
                                     float pixel_height,
                                     const char* text, size_t text_length,
                                     uint32_t color_argb) {
    return gk_canvas_draw_ttf_text_chain_utf8(canvas, font, font ? 1u : 0u,
                                              x, y, pixel_height,
                                              text, text_length, color_argb);
}

// ---------------------------------------------------------------------------
// Bridge dispatch for non-C language runtimes (WASM guests and any binding
// that prefers the shared request-struct ABI over direct FFI). Only the
// GK_CANVAS_OP_TTF_* operations are handled here; canvas operations belong
// to gk_canvas_bridge_dispatch.
// ---------------------------------------------------------------------------
int32_t gk_ttf_bridge_dispatch(gk_canvas_t* canvas,
                               const gk_canvas_request_t* request) {
    if (!request) return gk_error_result(GK_ERR_INVAL);
    float pixel_height = 0.0f;
    memcpy(&pixel_height, &request->ttf_pixel_height_bits,
           sizeof(pixel_height));
    const gk_ttf_font_t* fonts = (const gk_ttf_font_t*)request->ttf_fonts;
    switch (request->op) {
    case GK_CANVAS_OP_TTF_VALIDATE:
        if (!request->ttf_data || !request->ttf_data_size)
            return gk_error_result(GK_ERR_INVAL);
        return gk_ttf_validate(request->ttf_data, request->ttf_data_size,
                               request->ttf_font_index);
    case GK_CANVAS_OP_TTF_INIT:
        if (!request->ttf_fonts || !request->ttf_data ||
            !request->ttf_data_size)
            return gk_error_result(GK_ERR_INVAL);
        return gk_ttf_init_index((gk_ttf_font_t*)request->ttf_fonts,
                                 request->ttf_data, request->ttf_data_size,
                                 request->ttf_font_index);
    case GK_CANVAS_OP_TTF_INIT_CHECKED:
        if (!request->ttf_fonts || !request->ttf_data ||
            !request->ttf_data_size)
            return gk_error_result(GK_ERR_INVAL);
        return gk_ttf_init_index_checked((gk_ttf_font_t*)request->ttf_fonts,
                                         request->ttf_data,
                                         request->ttf_data_size,
                                         request->ttf_font_index);
    case GK_CANVAS_OP_TTF_LINE_HEIGHT:
        if (!fonts || !request->ttf_result)
            return gk_error_result(GK_ERR_INVAL);
        return gk_ttf_line_height(fonts, pixel_height, request->ttf_result);
    case GK_CANVAS_OP_TTF_MEASURE:
        if (!fonts || !request->ttf_result ||
            (!request->text && request->text_length))
            return gk_error_result(GK_ERR_INVAL);
        return gk_ttf_measure_text_chain_utf8(
            fonts, request->ttf_font_count, pixel_height,
            (const char*)request->text, request->text_length,
            request->ttf_result);
    case GK_CANVAS_OP_TTF_DRAW:
        if (!canvas || !fonts || (!request->text && request->text_length))
            return gk_error_result(GK_ERR_INVAL);
        return gk_canvas_draw_ttf_text_chain_utf8(
            canvas, fonts, request->ttf_font_count,
            request->a[0], request->a[1], pixel_height,
            (const char*)request->text, request->text_length,
            request->color);
    case GK_CANVAS_OP_TTF_CACHE_CLEAR:
        gk_ttf_cache_clear();
        return 0;
    default:
        return gk_error_result(GK_ERR_INVAL);
    }
}
