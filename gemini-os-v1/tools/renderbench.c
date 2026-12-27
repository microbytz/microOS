#include <gemini/gemini.h>
#include <stdio.h>
#include <stdlib.h>

#define BENCH_WIDTH 64u
#define BENCH_HEIGHT 48u
#define BENCH_FRAMES 16u
#define BENCH_PIXELS (BENCH_WIDTH * BENCH_HEIGHT)
#define PATCH_WIDTH 16u
#define PATCH_HEIGHT 12u
#define PATCH_STRIDE 20u
#define PATCH_PIXELS (PATCH_WIDTH * PATCH_HEIGHT)
#define CAP_TEST_WIDTH 2048u
#define CAP_TEST_HEIGHT 2048u
#define CAP_TEST_PIXELS ((CAP_TEST_WIDTH + 1u) * CAP_TEST_HEIGHT)

static uint32_t frame_pixels[BENCH_PIXELS];
static uint32_t patch_pixels[PATCH_STRIDE * PATCH_HEIGHT];
static uint32_t patch_scratch[PATCH_PIXELS];

static uint64_t read_cycles(void) {
    uint32_t low, high;
    __asm__ volatile("rdtsc" : "=a"(low), "=d"(high) : : "memory");
    return ((uint64_t)high << 32) | low;
}

static void print_result(const char *name, uint32_t frames, uint32_t pixels,
                         uint32_t calls, uint32_t ticks, uint64_t cycles) {
    printf("RENDERBENCH:%s frames=%u pixels=%u calls=%u ticks=%u cycles=%u:%u\n",
           name, frames, pixels, calls, ticks,
           (uint32_t)(cycles >> 32), (uint32_t)cycles);
}

int main(void) {
    gk_canvas_t canvas;
    gk_win_t win = gk_win_create_content(60, 50, BENCH_WIDTH, BENCH_HEIGHT,
                                         "Render benchmark");
    if (!win) goto fail;
    uint32_t ticks_start;
    uint64_t cycles_start;

    for (uint32_t y = 0; y < BENCH_HEIGHT; y++) {
        for (uint32_t x = 0; x < BENCH_WIDTH; x++) {
            uint32_t r = (x * 255u) / (BENCH_WIDTH - 1u);
            uint32_t g = (y * 255u) / (BENCH_HEIGHT - 1u);
            uint32_t b = ((x ^ y) * 255u) / (BENCH_WIDTH - 1u);
            frame_pixels[y * BENCH_WIDTH + x] = (r << 16) | (g << 8) | b;
        }
    }
    if (gk_canvas_init(&canvas, BENCH_WIDTH, BENCH_HEIGHT, BENCH_WIDTH,
                       frame_pixels, BENCH_PIXELS) < 0) goto fail;
    const uint32_t sprite[] = {0x00010203u, 0x00040506u,
                               0x00070809u, 0x000A0B0Cu};
    if (gk_canvas_blit(&canvas, 0, 0, sprite, 2, 2, 2, 4) < 0) goto fail;
    gk_canvas_blend_rect(&canvas, 30, 35, 2, 2, 0x80FF0000u);
    gk_canvas_draw_circle(&canvas, 16, 24, 9, 0x00FFFFFFu);
    gk_canvas_fill_ellipse(&canvas, 48, 24, 8, 12, 0x00FF8000u);
    if (gk_canvas_draw_text_default(&canvas, 40, 4, "A",
                                    0xFFFF00FFu) < 0) goto fail;
    const gk_canvas_point_t triangle[] = {{4, 4}, {20, 4}, {12, 18}};
    int32_t intersections[3];
    if (gk_canvas_fill_polygon(&canvas, triangle, 3, intersections, 3,
                               0x0000FF00u) < 0) goto fail;
    if (frame_pixels[35 * BENCH_WIDTH + 30] != 0x00BC5E7Bu) goto fail;
    if (frame_pixels[24 * BENCH_WIDTH + 48] != 0x00FF8000u) goto fail;
    if (frame_pixels[8 * BENCH_WIDTH + 12] != 0x0000FF00u) goto fail;
    if (frame_pixels[4 * BENCH_WIDTH + 43] != 0x00FF00FFu) goto fail;
    if (gk_canvas_present(&canvas, win, 0, 0) < 0) goto fail;
    uint32_t shape_sample = 0;
    if (gk_read_pixels(win, 48, 24, 1, 1, &shape_sample) < 0 ||
        (shape_sample & 0x00FFFFFFu) != 0x00FF8000u) goto fail;
    if (gk_read_pixels(win, 12, 8, 1, 1, &shape_sample) < 0 ||
        (shape_sample & 0x00FFFFFFu) != 0x0000FF00u) goto fail;
    if (gk_read_pixels(win, 0, 0, 1, 1, &shape_sample) < 0 ||
        (shape_sample & 0x00FFFFFFu) != 0x00010203u) goto fail;
    if (gk_read_pixels(win, 30, 35, 1, 1, &shape_sample) < 0 ||
        (shape_sample & 0x00FFFFFFu) != 0x00BC5E7Bu) goto fail;
    if (gk_read_pixels(win, 43, 4, 1, 1, &shape_sample) < 0 ||
        (shape_sample & 0x00FFFFFFu) != 0x00FF00FFu) goto fail;
    uint32_t padded_pixels[] = {
        0x000A0B0Cu, 0x000D0E0Fu, 0xDEADBEEFu,
        0x00101112u, 0x00131415u, 0xDEADBEEFu
    };
    uint32_t present_scratch[4];
    gk_canvas_t padded_canvas;
    if (gk_canvas_init(&padded_canvas, 2, 2, 3, padded_pixels, 6) < 0 ||
        gk_canvas_present_atomic(&padded_canvas, win, 28, 28,
                                 present_scratch, 4) < 0) goto fail;
    if (gk_read_pixels(win, 28, 28, 1, 1, &shape_sample) < 0 ||
        (shape_sample & 0x00FFFFFFu) != 0x000A0B0Cu) goto fail;

    if (GK_GUI_MAX_BLIT_PIXELS != CAP_TEST_WIDTH * CAP_TEST_HEIGHT) goto fail;
    uint32_t* cap_pixels =
        (uint32_t*)malloc(CAP_TEST_PIXELS * sizeof(uint32_t));
    if (!cap_pixels) goto fail;
    for (uint32_t i = 0; i < CAP_TEST_PIXELS; i += 1024u) cap_pixels[i] = 0;
    cap_pixels[CAP_TEST_PIXELS - 1u] = 0;
    for (uint32_t y = 0; y < BENCH_HEIGHT; y++)
        for (uint32_t x = 0; x < BENCH_WIDTH; x++)
            cap_pixels[y * CAP_TEST_WIDTH + x] =
                frame_pixels[y * BENCH_WIDTH + x];
    if (gk_blit(win, 0, 0, CAP_TEST_WIDTH, CAP_TEST_HEIGHT, cap_pixels) < 0 ||
        gk_read_pixels(win, BENCH_WIDTH - 1u, BENCH_HEIGHT - 1u, 1, 1,
                       &shape_sample) < 0 ||
        (shape_sample & 0x00FFFFFFu) !=
            frame_pixels[(BENCH_HEIGHT - 1u) * BENCH_WIDTH + BENCH_WIDTH - 1u]) {
        free(cap_pixels);
        goto fail;
    }
    if (gk_blit(win, 0, 0, CAP_TEST_WIDTH + 1u, CAP_TEST_HEIGHT,
                cap_pixels) != -GK_ERR_FAULT ||
        gk_read_pixels(win, 0, 0, CAP_TEST_WIDTH + 1u, CAP_TEST_HEIGHT,
                       cap_pixels) != -GK_ERR_FAULT) {
        free(cap_pixels);
        goto fail;
    }
    free(cap_pixels);
    gk_write(1, "RENDERBENCH:cap\n", 16);

    for (uint32_t y = 0; y < PATCH_HEIGHT; y++) {
        for (uint32_t x = 0; x < PATCH_WIDTH; x++)
            patch_pixels[y * PATCH_STRIDE + x] =
                0x00550000u | (y << 8) | x;
        for (uint32_t x = PATCH_WIDTH; x < PATCH_STRIDE; x++)
            patch_pixels[y * PATCH_STRIDE + x] = 0xDEADBEEFu;
    }
    gk_canvas_t patch;
    if (gk_canvas_init(&patch, PATCH_WIDTH, PATCH_HEIGHT, PATCH_STRIDE,
                       patch_pixels, PATCH_STRIDE * PATCH_HEIGHT) < 0) goto fail;
    gk_sleep_ms(250);
    gk_write(1, "RENDERBENCH:start\n", 18);
    ticks_start = gk_ticks();
    cycles_start = read_cycles();
    for (uint32_t frame = 0; frame < BENCH_FRAMES; frame++)
        if (gk_canvas_present_rect(&patch, win, 24, 22, 0, 0,
                                   PATCH_WIDTH, PATCH_HEIGHT) < 0) goto fail;
    uint64_t partial_row_cycles = read_cycles() - cycles_start;
    uint32_t partial_row_ticks = gk_ticks() - ticks_start;
    print_result("partial-row", BENCH_FRAMES, PATCH_PIXELS,
                 BENCH_FRAMES * PATCH_HEIGHT, partial_row_ticks,
                 partial_row_cycles);

    ticks_start = gk_ticks();
    cycles_start = read_cycles();
    for (uint32_t frame = 0; frame < BENCH_FRAMES; frame++)
        if (gk_canvas_present_rect_atomic(
                &patch, win, 24, 22, 0, 0, PATCH_WIDTH, PATCH_HEIGHT,
                patch_scratch, PATCH_PIXELS) < 0) goto fail;
    uint64_t partial_atomic_cycles = read_cycles() - cycles_start;
    uint32_t partial_atomic_ticks = gk_ticks() - ticks_start;
    print_result("partial-atomic", BENCH_FRAMES, PATCH_PIXELS,
                 BENCH_FRAMES, partial_atomic_ticks, partial_atomic_cycles);
    if (gk_read_pixels(win, 24, 22, 1, 1, &shape_sample) < 0 ||
        (shape_sample & 0x00FFFFFFu) != patch_pixels[0]) goto fail;

    ticks_start = gk_ticks();
    cycles_start = read_cycles();
    for (uint32_t frame = 0; frame < BENCH_FRAMES; frame++) {
        for (uint32_t y = 0; y < BENCH_HEIGHT; y++) {
            for (uint32_t x = 0; x < BENCH_WIDTH; x++) {
                if (gk_set_pixel(win, (int)x, (int)y,
                                 frame_pixels[y * BENCH_WIDTH + x]) < 0) goto fail;
            }
        }
    }
    uint64_t primitive_cycles = read_cycles() - cycles_start;
    uint32_t primitive_ticks = gk_ticks() - ticks_start;
    print_result("primitive", BENCH_FRAMES, BENCH_PIXELS,
                 BENCH_FRAMES * BENCH_PIXELS,
                 primitive_ticks, primitive_cycles);

    ticks_start = gk_ticks();
    cycles_start = read_cycles();
    for (uint32_t frame = 0; frame < BENCH_FRAMES; frame++)
        if (gk_canvas_present(&canvas, win, 0, 0) < 0) goto fail;
    uint64_t bulk_cycles = read_cycles() - cycles_start;
    uint32_t bulk_ticks = gk_ticks() - ticks_start;
    print_result("bulk", BENCH_FRAMES, BENCH_PIXELS, BENCH_FRAMES,
                 bulk_ticks, bulk_cycles);

    gk_sleep_ms(250);
    gk_write(1, "RENDERBENCH:done\n", 17);
    return 0;

fail:
    gk_write(1, "RENDERBENCH:FAIL\n", 17);
    return 1;
}
