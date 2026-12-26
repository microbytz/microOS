#include <gemini/gemini.h>

#define DEMO_WIDTH 320u
#define DEMO_HEIGHT 180u
#define PROGRESS_X 16u
#define PROGRESS_Y 154u
#define PROGRESS_WIDTH 288u
#define PROGRESS_HEIGHT 8u

static uint32_t demo_pixels[DEMO_WIDTH * DEMO_HEIGHT];
static uint32_t present_scratch[PROGRESS_WIDTH * PROGRESS_HEIGHT];

static int32_t build_scene(gk_canvas_t* canvas) {
    static const uint32_t badge[] = {
        0xFFFFD166u, 0xFFFFD166u, 0x00000000u, 0x00000000u,
        0xFFFFD166u, 0xFFEF476Fu, 0xFFEF476Fu, 0x00000000u,
        0x00000000u, 0xFFEF476Fu, 0xFFEF476Fu, 0xFFFFD166u,
        0x00000000u, 0x00000000u, 0xFFFFD166u, 0xFFFFD166u
    };
    static const gk_canvas_point_t mountain[] = {
        {124, 126}, {164, 72}, {205, 126}, {183, 126}, {164, 99}, {145, 126}
    };
    int32_t intersections[6];

    gk_canvas_clear(canvas, 0x00111D2Au);
    gk_canvas_fill_rect(canvas, 16, 14, 288, 34, 0x001B2A3Au);
    gk_canvas_draw_text_default(canvas, 26, 20, "GEMINI CANVAS",
                                0xFFFFD166u);
    gk_canvas_draw_text_default(canvas, 26, 34, "SOFTWARE RENDERER DEMO",
                                0xFFB8C7D9u);

    gk_canvas_fill_rect(canvas, 16, 58, 288, 80, 0x001B2A3Au);
    gk_canvas_draw_rect(canvas, 16, 58, 288, 80, 0x00364B5Fu);
    gk_canvas_fill_circle(canvas, 66, 98, 23, 0x0038CDB9u);
    gk_canvas_draw_circle(canvas, 66, 98, 23, 0xFFB8FFF1u);
    gk_canvas_fill_ellipse(canvas, 254, 98, 27, 18, 0x004C78D0u);
    if (gk_canvas_fill_polygon(canvas, mountain,
                               sizeof(mountain) / sizeof(mountain[0]),
                               intersections,
                               sizeof(intersections) / sizeof(intersections[0]),
                               0x0038CDB9u) < 0) return -1;
    gk_canvas_draw_polygon(canvas, mountain,
                           sizeof(mountain) / sizeof(mountain[0]),
                           0xFFFFD166u);
    if (gk_canvas_blend_blit_scaled(canvas, 218, 76, 32, 32,
                                    badge, 4, 4, 4, 16) < 0)
        return -1;
    gk_canvas_blend_rect(canvas, 218, 112, 64, 16, 0x705A85D6u);
    gk_canvas_draw_text_default(canvas, 230, 116, "SPRITES",
                                0xFFFFFFFFu);
    gk_canvas_draw_text_default(canvas, 26, 144, "ESC OR Q TO CLOSE",
                                0xFFB8C7D9u);
    gk_canvas_fill_rect(canvas, PROGRESS_X, PROGRESS_Y,
                        PROGRESS_WIDTH, PROGRESS_HEIGHT, 0x00202E3Du);
    return 0;
}

int main(void) {
    gk_canvas_t canvas;
    gk_win_t win = gk_win_create_content(110, 90, DEMO_WIDTH, DEMO_HEIGHT,
                                         "Gemini Canvas");
    if (!win || gk_canvas_init(&canvas, DEMO_WIDTH, DEMO_HEIGHT, DEMO_WIDTH,
                               demo_pixels, DEMO_WIDTH * DEMO_HEIGHT) < 0 ||
        build_scene(&canvas) < 0 ||
        gk_canvas_present(&canvas, win, 0, 0) < 0) goto fail;

    uint32_t sample = 0;
    if (gk_read_pixels(win, 66, 98, 1, 1, &sample) < 0 ||
        (sample & 0x00FFFFFFu) != 0x0038CDB9u) goto fail;
    if (gk_read_pixels(win, 218, 76, 1, 1, &sample) < 0 ||
        (sample & 0x00FFFFFFu) != 0x00FFD166u) goto fail;
    gk_write(1, "CANVASDEMO:passed\n", 18);

    uint32_t last_tick = gk_ticks();
    uint32_t progress = 0;
    int running = 1;
    while (running) {
        gk_event_t event;
        while (gk_poll_event(win, &event) > 0) {
            if (event.type == GK_EVT_KEY &&
                (event.d0 == 27 || event.d0 == 'q' || event.d0 == 'Q'))
                running = 0;
        }

        uint32_t tick = gk_ticks();
        if (tick != last_tick) {
            last_tick = tick;
            progress = (progress + 7u) % (PROGRESS_WIDTH - 7u);
            gk_canvas_fill_rect(&canvas, PROGRESS_X, PROGRESS_Y,
                                PROGRESS_WIDTH, PROGRESS_HEIGHT, 0x00202E3Du);
            gk_canvas_fill_rect(&canvas, PROGRESS_X + 2, PROGRESS_Y + 2,
                                progress, PROGRESS_HEIGHT - 4,
                                0x0038CDB9u);
            if (gk_canvas_present_rect_atomic(
                    &canvas, win, PROGRESS_X, PROGRESS_Y,
                    PROGRESS_X, PROGRESS_Y, PROGRESS_WIDTH, PROGRESS_HEIGHT,
                    present_scratch,
                    sizeof(present_scratch) / sizeof(present_scratch[0])) < 0)
                break;
        }
        gk_sleep_ms(16);
    }
    return 0;

fail:
    gk_write(1, "CANVASDEMO:FAIL\n", 16);
    return 1;
}
