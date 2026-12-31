#include <gemini/gemini.h>
#include <gemini/truetype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEMO_WIDTH 360u
#define DEMO_HEIGHT 150u
#define DEMO_PIXELS (DEMO_WIDTH * DEMO_HEIGHT)
#define COMPARE_WIDTH 160u
#define COMPARE_HEIGHT 36u
#define COMPARE_PIXELS (COMPARE_WIDTH * COMPARE_HEIGHT)

static void mark(const char* text, uint32_t length) {
    gk_write(1, text, length);
}

static uint64_t read_cycles(void) {
    uint32_t low, high;
    __asm__ volatile("rdtsc" : "=a"(low), "=d"(high) : : "memory");
    return ((uint64_t)high << 32) | low;
}

static uint32_t demo_pixels[DEMO_PIXELS];
static uint32_t precomposed_pixels[COMPARE_PIXELS];
static uint32_t decomposed_pixels[COMPARE_PIXELS];

static uint32_t count_changed(const uint32_t* pixels, uint32_t x0, uint32_t y0,
                              uint32_t width, uint32_t height,
                              uint32_t background) {
    uint32_t count = 0;
    for (uint32_t y = y0; y < y0 + height; y++) {
        for (uint32_t x = x0; x < x0 + width; x++) {
            if (pixels[y * DEMO_WIDTH + x] != background) count++;
        }
    }
    return count;
}

static uint8_t* read_font(size_t* size_out) {
    FILE* file = fopen("/APPS/VERDANA.TTF", "rb");
    if (!file) return 0;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return 0;
    }
    long size = ftell(file);
    if (size <= 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return 0;
    }
    uint8_t* data = (uint8_t*)malloc((size_t)size);
    if (!data || fread(data, 1, (size_t)size, file) != (size_t)size) {
        free(data);
        fclose(file);
        return 0;
    }
    fclose(file);
    *size_out = (size_t)size;
    return data;
}

int main(void) {
    mark("TTFDEMO:main\n", 13);
    static const char unicode_text[] =
        "\xCE\xB1\xCE\xB2\xCE\xB3 \xD0\x96\xD0\xB6 caf\xC3\xA9";
    size_t font_size = 0;
    uint8_t* font_data = read_font(&font_size);
    if (!font_data) goto fail;
    mark("TTFDEMO:font\n", 13);
    printf("TTFDEMO:loaded bytes=%u\n", (unsigned)font_size);

    gk_ttf_font_t font;
    if (gk_ttf_init(&font, font_data, font_size) < 0) goto fail;
    uint32_t small_line = 0, large_line = 0;
    uint32_t small_width = 0, large_width = 0;
    if (gk_ttf_line_height(&font, 10.0f, &small_line) < 0 ||
        gk_ttf_line_height(&font, 24.0f, &large_line) < 0 ||
        gk_ttf_measure_text_utf8(&font, 10.0f, "Scalable 10", 11,
                                 &small_width) < 0 ||
        gk_ttf_measure_text_utf8(&font, 24.0f, "Scalable 24", 11,
                                 &large_width) < 0 ||
        !small_line || large_line <= small_line ||
        !small_width || large_width <= small_width) goto fail;

    gk_canvas_t canvas;
    if (gk_canvas_init(&canvas, DEMO_WIDTH, DEMO_HEIGHT, DEMO_WIDTH,
                       demo_pixels, DEMO_PIXELS) < 0) goto fail;
    gk_canvas_clear(&canvas, 0x00101824u);
    if (gk_canvas_draw_ttf_text(&canvas, &font, 8, 5, 10.0f,
                                "Small scalable 10", 0xFFFFD166u) < 0)
        goto fail;
    if (gk_canvas_draw_ttf_text(&canvas, &font, 8, 27, 24.0f,
                                "Scalable 24", 0xFF8CE8FFu) < 0)
        goto fail;
    if (gk_canvas_draw_ttf_text(&canvas, &font, 8, 75, 22.0f,
                                unicode_text, 0xFFFFFFFFu) < 0)
        goto fail;
    if (gk_canvas_draw_ttf_text(&canvas, &font, 8, 120, 12.0f,
                                "TrueType Unicode canvas text",
                                0xFFB8C7D9u) < 0) goto fail;

    uint32_t small_ink = count_changed(demo_pixels, 8, 5, 280, 18,
                                       0x00101824u);
    uint32_t large_ink = count_changed(demo_pixels, 8, 27, 280, 42,
                                       0x00101824u);
    uint32_t unicode_ink = count_changed(demo_pixels, 8, 75, 330, 40,
                                         0x00101824u);
    printf("TTFDEMO:ink small=%u large=%u unicode=%u\n",
           small_ink, large_ink, unicode_ink);
    if (small_ink < 30 || large_ink < small_ink * 2u || unicode_ink < 100)
        goto fail;

    gk_canvas_t compare;
    if (gk_canvas_init(&compare, COMPARE_WIDTH, COMPARE_HEIGHT,
                       COMPARE_WIDTH, precomposed_pixels,
                       COMPARE_PIXELS) < 0) goto fail;
    if (gk_canvas_draw_ttf_text(&compare, &font, 0, 0, 18.0f,
                                "caf\xC3\xA9", 0xFFFFFFFFu) < 0) goto fail;
    if (gk_canvas_init(&compare, COMPARE_WIDTH, COMPARE_HEIGHT,
                       COMPARE_WIDTH, decomposed_pixels,
                       COMPARE_PIXELS) < 0) goto fail;
    if (gk_canvas_draw_ttf_text(&compare, &font, 0, 0, 18.0f,
                                "cafe\xCC\x81", 0xFFFFFFFFu) < 0) goto fail;
    if (memcmp(precomposed_pixels, decomposed_pixels,
               COMPARE_PIXELS * sizeof(uint32_t)) != 0) goto fail;
    gk_write(1, "TTFDEMO:compose\n", 16);

    gk_win_t win = gk_win_create_content(90, 80, DEMO_WIDTH, DEMO_HEIGHT,
                                         "TrueType canvas");
    if (!win) goto fail;
    if (gk_canvas_present(&canvas, win, 0, 0) < 0) goto fail;
    uint32_t* readback = (uint32_t*)malloc(DEMO_PIXELS * sizeof(uint32_t));
    if (!readback) goto fail;
    int presented = gk_read_pixels(win, 0, 0, DEMO_WIDTH, DEMO_HEIGHT,
                                   readback) == 0 &&
                    memcmp(readback, demo_pixels,
                           DEMO_PIXELS * sizeof(uint32_t)) == 0;
    free(readback);
    if (!presented) goto fail;

    static const char cache_text[] = "Glyph cache benchmark 0123456789";
    gk_ttf_cache_clear();
    uint64_t cold_start = read_cycles();
    if (gk_canvas_draw_ttf_text(&canvas, &font, 8, 5, 16.0f,
                                cache_text, 0xFFFFFFFFu) < 0) goto fail;
    uint64_t cold_cycles = read_cycles() - cold_start;
    uint64_t warm_cycles = 0;
    for (uint32_t pass = 0; pass < 4; pass++) {
        uint64_t pass_start = read_cycles();
        if (gk_canvas_draw_ttf_text(&canvas, &font, 8, 5, 16.0f,
                                    cache_text, 0xFFFFFFFFu) < 0) goto fail;
        warm_cycles += read_cycles() - pass_start;
    }
    uint32_t warm_average = (uint32_t)(warm_cycles / 4u);
    printf("TTFDEMO:cache cold=%u warm=%u\n",
           (uint32_t)cold_cycles, warm_average);
    if (!cold_cycles || !warm_average || warm_average >= cold_cycles) goto fail;

    gk_write(1, "TTFDEMO:passed\n", 15);
    free(font_data);
    return 0;

fail:
    gk_write(1, "TTFDEMO:FAIL\n", 13);
    free(font_data);
    return 1;
}
