// Host conformance tests for the Gemini SDK 1.3 ABI surface.
// Build with GEMKIT_HOST defined; link sdk/hostmock.c with this test.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <gemini/gemini.h>
#include <gemini/hostmock.h>

static int failures;

#define CHECK(expr) do { \
    if (!(expr)) { \
        printf("FAIL %d: %s\n", __LINE__, #expr); \
        failures++; \
    } \
} while (0)

static int find_trace(uint32_t number, gk_host_syscall_t* out) {
    for (uint32_t i = gk_host_trace_count(); i > 0; i--) {
        if (gk_host_trace_get(i - 1, out) && out->number == number) return 1;
    }
    return 0;
}

static void test_abi(void) {
    gk_host_reset();
    CHECK(gk_abi_version() == (int32_t)GEMINI_ABI_VERSION);
    CHECK(gk_abi_version_major((uint32_t)gk_abi_version()) == GEMINI_ABI_VERSION_MAJOR);
    CHECK(gk_abi_version_minor((uint32_t)gk_abi_version()) == GEMINI_ABI_VERSION_MINOR);
    CHECK(gk_has_capability(GK_CAP_GUI_CORE));
    CHECK(gk_has_capability(GK_CAP_FILE_IO));
    CHECK(gk_has_capability(GK_CAP_INPUT_MOUSE_EXTENDED));
    CHECK(gk_capabilities(1) == 0);
    CHECK(gk_capabilities(2) == -GK_ERR_INVAL);
    CHECK(gk_error_code(-GK_ERR_NOENT) == GK_ERR_NOENT);
    CHECK(!strcmp(gk_error_name(GK_ERR_AGAIN), "GK_ERR_AGAIN"));
    CHECK(!strcmp(gk_error_name(GK_ERR_AFNOSUPPORT), "GK_ERR_AFNOSUPPORT"));
}

static void test_gui(void) {
    static const char title[] = "conformance";
    gk_host_reset();
    CHECK(gk_win_create(10, 20, 8, 8, title) == 0);
    gk_win_t win = gk_win_create_content(10, 20, 40, 10, title);
    CHECK(win != 0);

    gk_host_syscall_t tr;
    CHECK(find_trace(GK_SYS_GUI_WIN_CREATE, &tr));
    CHECK(tr.a1 == 10 && tr.a2 == 20);
    CHECK(tr.a3 == ((42u << 16) | 32u));
    CHECK(tr.a4 == gk_host_ptr32(title));

    CHECK(gk_fill_rect(win, 0, 0, 40, 10, 0x112233u) == 0);
    CHECK(find_trace(GK_SYS_GUI_FILL_RECT, &tr));
    CHECK(tr.a4 == ((40u << 16) | 10u));
    CHECK(tr.a5 == 0x112233u);

    CHECK(gk_set_pixel(win, 39, 9, 0xaabbccu) == 0);
    CHECK(find_trace(GK_SYS_GUI_SET_PIXEL, &tr));
    CHECK(tr.a4 == 0);
    CHECK(tr.a5 == 0xaabbccu);

    uint32_t patch[4] = {1, 2, 3, 4};
    CHECK(gk_blit(win, 1, 1, 2, 2, patch) == 0);
    CHECK(find_trace(GK_SYS_GUI_BLIT, &tr));
    CHECK(tr.a4 == ((2u << 16) | 2u));
    CHECK(tr.a5 == gk_host_ptr32(patch));

    uint32_t out[400];
    memset(out, 0, sizeof(out));
    CHECK(gk_read_pixels(win, 0, 0, 40, 10, out) == 0);
    CHECK(out[0] == 0x112233u);
    CHECK(out[1 + 40] == 1 && out[2 + 40] == 2);
    CHECK(out[1 + 80] == 3 && out[2 + 80] == 4);
    CHECK(out[39 + 9 * 40] == 0xaabbccu);

    static const uint32_t types[] = {
        GK_EVT_KEY, GK_EVT_MOUSE_CLICK, GK_EVT_RESIZE,
        GK_EVT_MOUSE_DOWN, GK_EVT_MOUSE_UP, GK_EVT_MOUSE_MOVE, GK_EVT_MOUSE_DBLCLK
    };
    for (uint32_t i = 0; i < sizeof(types) / sizeof(types[0]); i++)
        CHECK(gk_host_push_event((int32_t)(uintptr_t)win, types[i], 65 + (int)i, 10, 1));
    for (uint32_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
        gk_event_t ev;
        memset(&ev, 0, sizeof(ev));
        CHECK(gk_poll_event(win, &ev) == 1);
        CHECK(ev.type == types[i]);
        CHECK(ev.d0 == 65 + i && ev.d1 == 10 && ev.d2 == 1);
    }
    {
        gk_event_t ev;
        CHECK(gk_poll_event(win, &ev) == 0);
    }

    CHECK(gk_win_set_title(win, "new title") == 0);
    CHECK(gk_win_minimize(win) == 0);
    CHECK(gk_win_restore(win) == 0);
    CHECK(gk_win_hide(win) == 0);
    CHECK(gk_win_set_content_geometry(win, -2, 300, 42, 12) == 0);
    CHECK(find_trace(GK_SYS_GUI_WIN_STATE, &tr));
    CHECK(tr.a2 == GK_WIN_STATE_GEOMETRY);
    CHECK(tr.a3 == ((300u << 16) | 65534u));
    CHECK(tr.a4 == ((44u << 16) | 34u));
}

static uint32_t count_syscalls(uint32_t number) {
    uint32_t matches = 0;
    for (uint32_t i = 0; i < gk_host_trace_count(); i++) {
        gk_host_syscall_t tr;
        if (gk_host_trace_get(i, &tr) && tr.number == number) matches++;
    }
    return matches;
}

static void test_canvas(void) {
    uint32_t pixels[40 * 10];
    gk_canvas_t canvas;
    CHECK(gk_canvas_init(&canvas, 40, 10, 40, pixels, 40 * 10) == 0);
    CHECK(gk_canvas_init(&canvas, 40, 10, 39, pixels, 40 * 10) == -GK_ERR_INVAL);
    CHECK(gk_canvas_init(&canvas, 40, 10, 40, pixels, 40 * 9) == -GK_ERR_INVAL);
    CHECK(gk_canvas_init(&canvas, 0, 10, 40, pixels, 40 * 10) == -GK_ERR_INVAL);

    CHECK(gk_canvas_init(&canvas, 40, 10, 40, pixels, 40 * 10) == 0);
    gk_canvas_clear(&canvas, 0x00112233u);
    gk_canvas_fill_rect(&canvas, -2, 1, 5, 3, 0x00AA0000u);
    gk_canvas_draw_rect(&canvas, 30, 2, 5, 4, 0x000000FFu);
    gk_canvas_draw_line(&canvas, -50, 9, 50, 9, 0x0000FF00u);
    CHECK(pixels[0] == 0x00112233u);
    CHECK(pixels[1 * 40] == 0x00AA0000u);
    CHECK(pixels[1 * 40 + 2] == 0x00AA0000u);
    CHECK(pixels[1 * 40 + 3] == 0x00112233u);
    CHECK(pixels[2 * 40 + 30] == 0x000000FFu);
    CHECK(pixels[3 * 40 + 32] == 0x00112233u);
    CHECK(pixels[5 * 40 + 34] == 0x000000FFu);
    CHECK(pixels[9 * 40] == 0x0000FF00u);
    CHECK(pixels[9 * 40 + 39] == 0x0000FF00u);

    gk_host_reset();
    gk_win_t win = gk_win_create_content(0, 0, 40, 10, "canvas");
    CHECK(win != 0);
    gk_host_trace_clear();
    for (uint32_t y = 0; y < canvas.height; y++)
        for (uint32_t x = 0; x < canvas.width; x++)
            CHECK(gk_set_pixel(win, (int)x, (int)y,
                               pixels[(size_t)y * canvas.stride + x]) == 0);
    CHECK(count_syscalls(GK_SYS_GUI_SET_PIXEL) == 40u * 10u);

    gk_host_trace_clear();
    CHECK(gk_canvas_present(&canvas, win, 0, 0) == 0);
    CHECK(count_syscalls(GK_SYS_GUI_BLIT) == 1);

    uint32_t readback[40 * 10];
    memset(readback, 0, sizeof(readback));
    CHECK(gk_read_pixels(win, 0, 0, 40, 10, readback) == 0);
    CHECK(readback[1 * 40] == pixels[1 * 40]);
    CHECK(readback[3 * 40 + 32] == pixels[3 * 40 + 32]);
    CHECK(readback[9 * 40 + 39] == pixels[9 * 40 + 39]);

    gk_canvas_set_pixel(&canvas, 0, 0, 0x00FFFF00u);
    gk_canvas_set_pixel(&canvas, 1, 0, 0x00FF00FFu);
    gk_host_trace_clear();
    CHECK(gk_canvas_present_rect(&canvas, win, -1, 0, 0, 0, 2, 2) == 0);
    CHECK(count_syscalls(GK_SYS_GUI_BLIT) == 2);
    CHECK(gk_read_pixels(win, 0, 0, 40, 10, readback) == 0);
    CHECK(readback[0] == 0x00FF00FFu);
    CHECK(readback[1] == 0x00112233u);

    gk_canvas_clear(&canvas, 0);
    gk_canvas_draw_line(&canvas, -5, -5, 5, 5, 0x0000A0FFu);
    CHECK(pixels[0] == 0x0000A0FFu);
    CHECK(pixels[5 * 40 + 5] == 0x0000A0FFu);
    CHECK(pixels[0 * 40 + 5] == 0);

    uint32_t padded[13];
    for (uint32_t i = 0; i < 13; i++) padded[i] = 0xDEADBEEFu;
    gk_canvas_t padded_canvas;
    CHECK(gk_canvas_init(&padded_canvas, 3, 3, 5, padded, 13) == 0);
    gk_canvas_clear(&padded_canvas, 0x00010203u);
    CHECK(padded[2] == 0x00010203u);
    CHECK(padded[3] == 0xDEADBEEFu);
    CHECK(padded[12] == 0x00010203u);
    gk_host_trace_clear();
    CHECK(gk_canvas_present(&padded_canvas, win, 10, 2) == 0);
    CHECK(count_syscalls(GK_SYS_GUI_BLIT) == 3);
    uint32_t padded_readback[9] = {0};
    CHECK(gk_read_pixels(win, 10, 2, 3, 3, padded_readback) == 0);
    for (uint32_t i = 0; i < 9; i++) CHECK(padded_readback[i] == 0x00010203u);

    uint32_t frame_scratch[9];
    gk_host_trace_clear();
    CHECK(gk_canvas_present_atomic(&padded_canvas, win, 10, 2,
                                   frame_scratch, 9) == 0);
    CHECK(count_syscalls(GK_SYS_GUI_BLIT) == 1);
    CHECK(gk_read_pixels(win, 10, 2, 3, 3, padded_readback) == 0);
    for (uint32_t i = 0; i < 9; i++) CHECK(padded_readback[i] == 0x00010203u);
    gk_host_trace_clear();
    CHECK(gk_canvas_present_atomic(&padded_canvas, win, 10, 2,
                                   frame_scratch, 8) == -GK_ERR_INVAL);
    CHECK(count_syscalls(GK_SYS_GUI_BLIT) == 0);

    gk_host_trace_clear();
    CHECK(gk_canvas_present_atomic(&canvas, win, 0, 0, 0, 0) == 0);
    CHECK(count_syscalls(GK_SYS_GUI_BLIT) == 1);

    uint32_t one_pixel = 0;
    CHECK(GK_GUI_MAX_BLIT_PIXELS == 2048u * 2048u);
    CHECK(gk_blit(win, -70000, 0, 2048, 2048, &one_pixel) == 0);
    CHECK(gk_read_pixels(win, -70000, 0, 2048, 2048, &one_pixel) == 0);
    CHECK(gk_blit(win, -70000, 0, 2049, 2048, &one_pixel) == -GK_ERR_FAULT);
    CHECK(gk_read_pixels(win, -70000, 0, 2049, 2048, &one_pixel) == -GK_ERR_FAULT);
}

static void test_canvas_ellipses(void) {
    uint32_t pixels[9 * 7];
    gk_canvas_t canvas;
    CHECK(gk_canvas_init(&canvas, 9, 7, 9, pixels, 9 * 7) == 0);

    gk_canvas_clear(&canvas, 0);
    gk_canvas_draw_circle(&canvas, 4, 3, 2, 0x00112233u);
    CHECK(pixels[1 * 9 + 4] == 0x00112233u);
    CHECK(pixels[3 * 9 + 2] == 0x00112233u);
    CHECK(pixels[3 * 9 + 6] == 0x00112233u);
    CHECK(pixels[5 * 9 + 4] == 0x00112233u);
    CHECK(pixels[3 * 9 + 4] == 0);

    gk_canvas_clear(&canvas, 0);
    gk_canvas_fill_ellipse(&canvas, 4, 3, 3, 2, 0x00445566u);
    CHECK(pixels[1 * 9 + 4] == 0x00445566u);
    CHECK(pixels[1 * 9 + 3] == 0);
    CHECK(pixels[2 * 9 + 2] == 0x00445566u);
    CHECK(pixels[2 * 9 + 6] == 0x00445566u);
    CHECK(pixels[2 * 9 + 1] == 0);
    CHECK(pixels[3 * 9 + 1] == 0x00445566u);
    CHECK(pixels[3 * 9 + 7] == 0x00445566u);
    CHECK(pixels[3 * 9] == 0);

    gk_canvas_clear(&canvas, 0);
    gk_canvas_draw_ellipse(&canvas, -1, -1, 2, 2, 0x00778899u);
    CHECK(pixels[0] == 0x00778899u);
    CHECK(pixels[1] == 0);

    gk_canvas_clear(&canvas, 0);
    gk_canvas_draw_ellipse(&canvas, 4, 3, 3, 0, 0x00ABCDEFu);
    for (uint32_t x = 1; x <= 7; x++)
        CHECK(pixels[3 * 9 + x] == 0x00ABCDEFu);
    CHECK(pixels[2 * 9 + 4] == 0);

    gk_canvas_clear(&canvas, 0);
    gk_canvas_fill_ellipse(&canvas, 4, 3, 0, 2, 0x00010203u);
    for (uint32_t y = 1; y <= 5; y++)
        CHECK(pixels[y * 9 + 4] == 0x00010203u);
    CHECK(pixels[3 * 9 + 3] == 0);

    gk_canvas_clear(&canvas, 0);
    gk_canvas_fill_circle(&canvas, 0, 0, 65535u, 0x000A0B0Cu);
    CHECK(pixels[0] == 0x000A0B0Cu);
    CHECK(pixels[6 * 9 + 8] == 0x000A0B0Cu);
    gk_canvas_fill_circle(&canvas, 4, 3, UINT32_MAX, 0x00FFFFFFu);
    CHECK(pixels[3 * 9 + 4] == 0x000A0B0Cu);
}

static void test_canvas_polygons(void) {
    uint32_t pixels[8 * 8];
    int32_t intersections[6];
    gk_canvas_t canvas;
    CHECK(gk_canvas_init(&canvas, 8, 8, 8, pixels, 8 * 8) == 0);

    const gk_canvas_point_t rectangle[] = {
        {1, 1}, {5, 1}, {5, 4}, {1, 4}
    };
    gk_canvas_clear(&canvas, 0);
    CHECK(gk_canvas_fill_polygon(&canvas, rectangle, 4, intersections, 4,
                                 0x00112233u) == 0);
    for (uint32_t y = 0; y < 8; y++)
        for (uint32_t x = 0; x < 8; x++)
            CHECK(pixels[y * 8 + x] ==
                  (x >= 1 && x < 5 && y >= 1 && y < 4 ? 0x00112233u : 0));
    CHECK(gk_canvas_fill_polygon(&canvas, rectangle, 4, intersections, 3,
                                 0x00FFFFFFu) == -GK_ERR_INVAL);
    CHECK(pixels[1 * 8 + 1] == 0x00112233u);

    const gk_canvas_point_t clipped[] = {
        {-2, -2}, {4, -2}, {4, 4}, {-2, 4}
    };
    gk_canvas_clear(&canvas, 0);
    CHECK(gk_canvas_fill_polygon(&canvas, clipped, 4, intersections, 4,
                                 0x00445566u) == 0);
    CHECK(pixels[0] == 0x00445566u);
    CHECK(pixels[3 * 8 + 3] == 0x00445566u);
    CHECK(pixels[3 * 8 + 4] == 0);

    const gk_canvas_point_t concave[] = {
        {1, 1}, {6, 1}, {6, 3}, {3, 3}, {3, 6}, {1, 6}
    };
    gk_canvas_clear(&canvas, 0);
    CHECK(gk_canvas_fill_polygon(&canvas, concave, 6, intersections, 6,
                                 0x00778899u) == 0);
    CHECK(pixels[2 * 8 + 5] == 0x00778899u);
    CHECK(pixels[4 * 8 + 2] == 0x00778899u);
    CHECK(pixels[4 * 8 + 4] == 0);

    const gk_canvas_point_t huge[] = {
        {INT32_MIN, INT32_MIN}, {INT32_MAX, INT32_MIN},
        {INT32_MAX, INT32_MAX}, {INT32_MIN, INT32_MAX}
    };
    gk_canvas_clear(&canvas, 0);
    CHECK(gk_canvas_fill_polygon(&canvas, huge, 4, intersections, 4,
                                 0x00010203u) == 0);
    CHECK(pixels[0] == 0x00010203u);
    CHECK(pixels[7 * 8 + 7] == 0x00010203u);

    gk_canvas_clear(&canvas, 0);
    gk_canvas_draw_polygon(&canvas, rectangle, 4, 0x00ABCDEFu);
    CHECK(pixels[1 * 8 + 1] == 0x00ABCDEFu);
    CHECK(pixels[1 * 8 + 3] == 0x00ABCDEFu);
    CHECK(pixels[2 * 8 + 3] == 0);
}

static void test_canvas_blit(void) {
    uint32_t pixels[5 * 4];
    const uint32_t sprite[8] = {
        1, 2, 3, 0xDEADBEEFu,
        4, 5, 6, 0xDEADBEEFu
    };
    gk_canvas_t canvas;
    CHECK(gk_canvas_init(&canvas, 5, 4, 5, pixels, 5 * 4) == 0);
    gk_canvas_clear(&canvas, 0);
    CHECK(gk_canvas_blit(&canvas, 1, 1, sprite, 3, 2, 4, 8) == 0);
    CHECK(pixels[1 * 5 + 1] == 1 && pixels[1 * 5 + 3] == 3);
    CHECK(pixels[2 * 5 + 1] == 4 && pixels[2 * 5 + 3] == 6);
    CHECK(pixels[1 * 5 + 4] == 0);

    gk_canvas_clear(&canvas, 0);
    CHECK(gk_canvas_blit(&canvas, -1, -1, sprite, 3, 2, 4, 8) == 0);
    CHECK(pixels[0] == 5 && pixels[1] == 6);
    CHECK(pixels[1 * 5] == 0);

    gk_canvas_clear(&canvas, 0);
    CHECK(gk_canvas_blit_rect(&canvas, 0, 0, sprite, 3, 2, 4, 8,
                              -1, -1, 4, 3) == 0);
    CHECK(pixels[1 * 5 + 1] == 1);
    CHECK(pixels[2 * 5 + 3] == 6);
    CHECK(pixels[0] == 0);

    CHECK(gk_canvas_blit(&canvas, 0, 0, sprite, 3, 2, 4, 6) == -GK_ERR_INVAL);
    CHECK(gk_canvas_blit(&canvas, 0, 0, sprite, 3, 2, 2, 8) == -GK_ERR_INVAL);
    CHECK(gk_canvas_blit_rect(&canvas, 0, 0, sprite, 3, 2, 4, 8,
                              8, 8, 2, 2) == 0);
    CHECK(gk_canvas_blit_rect(&canvas, 0, 0, sprite, 3, 2, 4, 8,
                              0, 0, 0, 2) == 0);
}

static void test_canvas_scaled_blit(void) {
    uint32_t pixels[6 * 5];
    const uint32_t source[] = {
        0x00FF0000u, 0x0000FF00u, 0xDEADBEEFu,
        0x000000FFu, 0x00FFFFFFu, 0xDEADBEEFu
    };
    gk_canvas_t canvas;
    CHECK(gk_canvas_init(&canvas, 6, 5, 6, pixels, 6 * 5) == 0);
    gk_canvas_clear(&canvas, 0);
    CHECK(gk_canvas_blit_scaled(&canvas, 1, 0, 4, 4, source,
                                2, 2, 3, 6) == 0);
    CHECK(pixels[0] == 0);
    CHECK(pixels[1] == 0x00FF0000u && pixels[2] == 0x00FF0000u);
    CHECK(pixels[3] == 0x0000FF00u && pixels[4] == 0x0000FF00u);
    CHECK(pixels[2 * 6 + 1] == 0x000000FFu);
    CHECK(pixels[3 * 6 + 4] == 0x00FFFFFFu);

    gk_canvas_clear(&canvas, 0);
    CHECK(gk_canvas_blit_scaled(&canvas, -2, -1, 4, 4, source,
                                2, 2, 3, 6) == 0);
    CHECK(pixels[0] == 0x0000FF00u);
    CHECK(pixels[1] == 0x0000FF00u);
    CHECK(pixels[6] == 0x00FFFFFFu);
    CHECK(pixels[7] == 0x00FFFFFFu);
    CHECK(gk_canvas_blit_scaled(&canvas, 0, 0, 2, 2, source,
                                2, 2, 3, 4) == -GK_ERR_INVAL);

    uint32_t alpha_pixels[4 * 2];
    const uint32_t alpha_source[] = {0x80FF0000u, 0x0000FF00u};
    gk_canvas_t alpha_canvas;
    CHECK(gk_canvas_init(&alpha_canvas, 4, 2, 4, alpha_pixels, 4 * 2) == 0);
    gk_canvas_clear(&alpha_canvas, 0x000000FFu);
    CHECK(gk_canvas_blend_blit_scaled(&alpha_canvas, 0, 0, 4, 2,
                                      alpha_source, 2, 1, 2, 2) == 0);
    CHECK(alpha_pixels[0] == 0x0080007Fu);
    CHECK(alpha_pixels[1] == 0x0080007Fu);
    CHECK(alpha_pixels[2] == 0x000000FFu);
    CHECK(alpha_pixels[7] == 0x000000FFu);
}

static void test_canvas_alpha(void) {
    uint32_t pixels[4];
    const uint32_t sprite[] = {
        0x80FF0000u, 0x0000FF00u,
        0xFFFFFFFFu, 0xFF0000FFu
    };
    gk_canvas_t canvas;
    CHECK(gk_canvas_init(&canvas, 2, 2, 2, pixels, 4) == 0);
    gk_canvas_clear(&canvas, 0x000000FFu);
    gk_canvas_blend_pixel(&canvas, 0, 0, 0x80FF0000u);
    CHECK(pixels[0] == 0x0080007Fu);
    gk_canvas_blend_pixel(&canvas, 1, 0, 0x00FFFFFFu);
    CHECK(pixels[1] == 0x000000FFu);
    gk_canvas_blend_pixel(&canvas, 0, 1, 0xFFFF0000u);
    CHECK(pixels[2] == 0x00FF0000u);

    gk_canvas_blend_rect(&canvas, -1, 1, 2, 2, 0x8000FF00u);
    CHECK(pixels[2] == 0x007F8000u);
    CHECK(pixels[3] == 0x000000FFu);

    gk_canvas_clear(&canvas, 0x000000FFu);
    CHECK(gk_canvas_blend_blit(&canvas, 0, 0, sprite, 2, 2, 2, 4) == 0);
    CHECK(pixels[0] == 0x0080007Fu);
    CHECK(pixels[1] == 0x000000FFu);
    CHECK(pixels[2] == 0x00FFFFFFu);
    CHECK(pixels[3] == 0x000000FFu);

    gk_canvas_clear(&canvas, 0x000000FFu);
    CHECK(gk_canvas_blend_blit_rect(&canvas, 0, 0, sprite, 2, 2, 2, 4,
                                    -1, 0, 2, 1) == 0);
    CHECK(pixels[0] == 0x000000FFu);
    CHECK(pixels[1] == 0x0080007Fu);
}

static void test_canvas_text(void) {
    uint32_t pixels[10 * 8];
    static const uint8_t glyph_data[36] = {
        255, 0,   0,   0, 0, 255, 0,   0, 255, 0,   0,   0,
        255, 0,   255, 0, 0, 255, 0,   0, 255, 0,   255, 0,
        255, 0,   255, 0, 0, 128, 0,   0, 255, 0,   255, 0
    };
    gk_bitmap_font_t font = {
        '?', 3, 3, 3, 4, 4, 4, 12, glyph_data, sizeof(glyph_data),
        GK_BITMAP_FONT_COVERAGE8
    };
    gk_canvas_t canvas;
    CHECK(gk_canvas_init(&canvas, 10, 8, 10, pixels, 10 * 8) == 0);
    gk_canvas_clear(&canvas, 0x000000FFu);
    CHECK(gk_canvas_draw_text(&canvas, &font, 1, 1, "A\nA",
                              0x80FF0000u) == 0);
    CHECK(pixels[1 * 10 + 1] == 0x0080007Fu);
    CHECK(pixels[1 * 10 + 2] == 0x000000FFu);
    CHECK(pixels[2 * 10 + 2] == 0x004000BFu);
    CHECK(pixels[5 * 10 + 1] == 0x0080007Fu);

    font.data_capacity--;
    CHECK(gk_canvas_draw_text(&canvas, &font, 0, 0, "A",
                              0xFFFFFFFFu) == -GK_ERR_INVAL);
    font.data_capacity++;
    CHECK(gk_canvas_draw_text(&canvas, &font, 0, 0, 0,
                              0xFFFFFFFFu) == -GK_ERR_INVAL);

    uint32_t default_pixels[16 * 16];
    gk_canvas_t default_canvas;
    CHECK(gk_canvas_init(&default_canvas, 16, 16, 16, default_pixels,
                         16 * 16) == 0);
    gk_canvas_clear(&default_canvas, 0);
    CHECK(gk_canvas_draw_text_default(&default_canvas, 0, 0, "A\n?",
                                      0xFFFFFFFFu) == 0);
    CHECK(default_pixels[3] == 0x00FFFFFFu);
    CHECK(default_pixels[4] == 0x00FFFFFFu);
    CHECK(default_pixels[0] == 0);
    CHECK(default_pixels[8 * 16 + 2] == 0x00FFFFFFu);
    const char unsupported[] = {(char)0xFF, 0};
    CHECK(gk_canvas_draw_text_default(&default_canvas, 8, 8, unsupported,
                                      0xFFFFFFFFu) == 0);
    CHECK(default_pixels[8 * 16 + 10] == 0x00FFFFFFu);

    uint32_t composed_pixels[40 * 8], decomposed_pixels[40 * 8];
    gk_canvas_t composed_canvas, decomposed_canvas;
    CHECK(gk_canvas_init(&composed_canvas, 40, 8, 40, composed_pixels,
                         40 * 8) == 0);
    CHECK(gk_canvas_init(&decomposed_canvas, 40, 8, 40, decomposed_pixels,
                         40 * 8) == 0);
    gk_canvas_clear(&composed_canvas, 0);
    gk_canvas_clear(&decomposed_canvas, 0);
    CHECK(gk_canvas_draw_text_default(&composed_canvas, 0, 0, "caf\xC3\xA9",
                                      0xFFFFFFFFu) == 0);
    CHECK(gk_canvas_draw_text_default(&decomposed_canvas, 0, 0,
                                      "cafe\xCC\x81", 0xFFFFFFFFu) == 0);
    CHECK(composed_pixels[28] == 0x00FFFFFFu);
    CHECK(memcmp(composed_pixels, decomposed_pixels,
                 sizeof(composed_pixels)) == 0);

    uint32_t custom_accent_pixel[1] = {0};
    gk_canvas_t custom_accent_canvas;
    gk_bitmap_font_t custom_accent_font = {
        0x00E9, 1, 1, 1, 1, 1, 1, 1,
        (const uint8_t[]){255}, 1, GK_BITMAP_FONT_COVERAGE8
    };
    CHECK(gk_canvas_init(&custom_accent_canvas, 1, 1, 1,
                         custom_accent_pixel, 1) == 0);
    CHECK(gk_canvas_draw_text_utf8(&custom_accent_canvas,
                                   &custom_accent_font, 0, 0,
                                   "\xC3\xA9", 2, 0xFFFFFFFFu) == 0);
    CHECK(custom_accent_pixel[0] == 0x00FFFFFFu);

    gk_canvas_clear(&composed_canvas, 0);
    CHECK(gk_canvas_draw_text_default(&composed_canvas, 0, 0,
                                      "\xF0\x9F\x98\x80", 0xFFFFFFFFu) == 0);
    CHECK(composed_pixels[2] == 0x00FFFFFFu);
}

static void test_files(void) {
    gk_host_reset();
    char priv[64];
    CHECK(gk_private_dir(priv, sizeof(priv)) == 0);
    CHECK(!strcmp(priv, "/APPPRIVATE/0123456789ABCDEF0123456789ABCDEF"));

    char path[128], renamed[128], subdir[128];
    snprintf(path, sizeof(path), "%s/TEST.TXT", priv);
    snprintf(renamed, sizeof(renamed), "%s/RENAMED.TXT", priv);
    snprintf(subdir, sizeof(subdir), "%s/SUB", priv);

    int fd = gk_open(path, GK_OPEN_RDWR | GK_OPEN_CREATE | GK_OPEN_TRUNC);
    CHECK(fd >= 3);
    CHECK(gk_write(fd, "hello", 5) == 5);
    CHECK(gk_lseek(fd, 0, GK_SEEK_SET) == 0);
    char buf[16] = {0};
    CHECK(gk_read(fd, buf, 5) == 5);
    CHECK(!strcmp(buf, "hello"));

    gk_stat_t st;
    memset(&st, 0, sizeof(st));
    CHECK(gk_fstat(fd, &st) == 0);
    CHECK(st.size == 5 && GK_S_ISREG(st.mode));
    CHECK(gk_ftruncate(fd, 3) == 0);
    memset(&st, 0, sizeof(st));
    CHECK(gk_stat(path, &st) == 0);
    CHECK(st.size == 3);
    CHECK(gk_close(fd) == 0);

    CHECK(gk_rename(path, renamed) == 0);
    CHECK(gk_open(path, GK_OPEN_READ) == -GK_ERR_NOENT);
    fd = gk_open(renamed, GK_OPEN_READ);
    CHECK(fd >= 3);
    CHECK(gk_close(fd) == 0);

    CHECK(gk_mkdir(subdir) == 0);
    char dirpath[128];
    snprintf(dirpath, sizeof(dirpath), "%s", priv);
    int dfd = gk_open(dirpath, GK_OPEN_READ);
    CHECK(dfd >= 3);
    uint8_t dent[256];
    int bytes = gk_getdents(dfd, dent, sizeof(dent));
    CHECK(bytes > 0);
    int saw_file = 0, saw_dir = 0;
    for (int off = 0; off < bytes;) {
        uint16_t reclen = *(uint16_t*)(dent + off + 4);
        const char* name = (const char*)(dent + off + 7);
        if (!strcmp(name, "RENAMED.TXT")) saw_file = 1;
        if (!strcmp(name, "SUB")) saw_dir = 1;
        off += reclen;
    }
    CHECK(saw_file && saw_dir);
    CHECK(gk_close(dfd) == 0);

    CHECK(gk_unlink(renamed) == 0);
    CHECK(gk_rmdir(subdir) == 0);
    CHECK(gk_open(renamed, GK_OPEN_READ) == -GK_ERR_NOENT);
    CHECK(gk_error_code(gk_open(renamed, GK_OPEN_READ)) == GK_ERR_NOENT);
}

static void test_pipe_and_system(void) {
    gk_host_reset();
    int fds[2] = {-1, -1};
    CHECK(gk_pipe(fds) == 0);
    CHECK(fds[0] >= 3 && fds[1] >= 3);
    CHECK(gk_write(fds[1], "abc", 3) == 3);
    int dup_read = gk_dup(fds[0]);
    CHECK(dup_read >= 3 && dup_read != fds[0]);
    char buf[4] = {0};
    CHECK(gk_read(dup_read, buf, 3) == 3);
    CHECK(!strcmp(buf, "abc"));
    CHECK(gk_close(dup_read) == 0);
    CHECK(gk_close(fds[0]) == 0);
    CHECK(gk_close(fds[1]) == 0);

    CHECK(gk_getpid() == 1234);
    gk_host_set_ticks(36);
    CHECK(gk_ticks() == 36);
    gk_sleep_ms(1000);
    CHECK(gk_ticks() == 54);

    gk_rtc_time_t rtc;
    memset(&rtc, 0, sizeof(rtc));
    CHECK(gk_rtc_read(&rtc) == 0);
    CHECK(rtc.year == 2025 && rtc.month == 1 && rtc.day == 1);
    CHECK(rtc.unix_time == 1735689600u);

    gk_timeval_t tv;
    CHECK(gk_gettimeofday(&tv) == 0);
    CHECK(tv.seconds == 1735689600u);

    gk_tms_t tms;
    CHECK(gk_times(&tms) == gk_ticks());
    CHECK(tms.utime == gk_ticks());

    gk_proc_ent_t rows[2];
    CHECK(gk_proc_list(rows, 2) == 1);
    CHECK(rows[0].pid == 1234 && !strcmp(rows[0].name, "hosttest"));
    CHECK(gk_isatty(1) == 1);

    uint32_t old_handler = 99;
    CHECK(gk_sigaction(GK_SIGUSR1, GK_SIG_IGN, &old_handler) == 0);
    CHECK(old_handler == GK_SIG_DFL);
    uint32_t mask = 1u << GK_SIGUSR1, old_mask = 99;
    CHECK(gk_sigprocmask(GK_SIG_BLOCK, &mask, &old_mask) == 0);
    CHECK(old_mask == 0);
    CHECK(gk_alarm(1) == 0);
    CHECK(gk_pause() == -GK_ERR_INTR);
    uint32_t lflag = 0;
    CHECK(gk_tcgetattr(1, &lflag) == 0);
    CHECK((lflag & GK_TTY_ECHO) != 0);
    lflag &= ~GK_TTY_ECHO;
    CHECK(gk_tcsetattr(1, 0, &lflag) == 0);
    lflag = 0;
    CHECK(gk_tcgetattr(1, &lflag) == 0);
    CHECK((lflag & GK_TTY_ECHO) == 0);

    CHECK(gk_app_install_busy() == 0);
    CHECK(gk_app_set_repo("https://repo.invalid") == 0);
    char repo[96] = {0};
    CHECK(gk_app_get_repo(repo, sizeof(repo)) == 0);
    CHECK(!strcmp(repo, "https://repo.invalid"));
}

static void test_sockets(void) {
    gk_host_reset();
    int fd = gk_socket(GK_SOCK_STREAM);
    CHECK(fd >= 3);
    gk_sockaddr_in sa = gk_ipv4(0x7f000001u, 80);
    CHECK(gk_connect(fd, &sa) == 0);
    CHECK(gk_send(fd, "ping", 4) == 4);
    const void* sent = 0;
    CHECK(gk_host_net_last_send(&sent) == 4);
    CHECK(!memcmp(sent, "ping", 4));

    CHECK(gk_host_net_feed(fd, "pong", 4) == 4);
    char buf[8] = {0};
    CHECK(gk_recv(fd, buf, 4) == 4);
    CHECK(!strcmp(buf, "pong"));
    CHECK(gk_recv(fd, buf, 4) == -GK_ERR_AGAIN);

    uint32_t ip = 0;
    CHECK(gk_resolve("localhost", &ip) == 0);
    CHECK(ip == 0x7f000001u);
    CHECK(gk_tls_connect(fd, "localhost") == 0);
    CHECK(gk_shutdown(fd) == 0);
    CHECK(gk_close(fd) == 0);

    int udp = gk_socket(GK_SOCK_DGRAM);
    CHECK(udp >= 3);
    CHECK(gk_bind(udp, &sa) == 0);
    CHECK(gk_sendto(udp, "u", 1, &sa) == 1);
    CHECK(gk_close(udp) == 0);
}


static uint32_t count_nonzero_pixels(const uint32_t* pixels, size_t count) {
    uint32_t result = 0;
    for (size_t i = 0; i < count; i++) if (pixels[i]) result++;
    return result;
}

static int rightmost_nonzero_column(const uint32_t* pixels,
                                    uint32_t width, uint32_t height) {
    for (int x = (int)width - 1; x >= 0; x--) {
        for (uint32_t y = 0; y < height; y++)
            if (pixels[y * width + (uint32_t)x]) return x;
    }
    return -1;
}

static uint16_t test_be16(const uint8_t* p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t test_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

static void test_put_be16(uint8_t* p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static size_t test_font_table_offset(const uint8_t* data, const char tag[4]) {
    uint32_t count = test_be16(data + 4);
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* record = data + 12 + i * 16;
        if (memcmp(record, tag, 4) == 0) return test_be32(record + 8);
    }
    return 0;
}

static size_t test_selected_cmap_offset(const uint8_t* data) {
    size_t cmap = test_font_table_offset(data, "cmap");
    if (!cmap) return 0;
    uint32_t count = test_be16(data + cmap + 2);
    size_t selected = 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* record = data + cmap + 4 + i * 8;
        uint32_t platform = test_be16(record);
        uint32_t encoding = test_be16(record + 2);
        if ((platform == 3 && (encoding == 1 || encoding == 10)) ||
            platform == 0)
            selected = cmap + test_be32(record + 4);
    }
    return selected;
}

static int test_patch_format4_delta(uint8_t* data, uint32_t codepoint,
                                    uint16_t delta) {
    size_t table = test_selected_cmap_offset(data);
    if (!table || test_be16(data + table) != 4) return 0;
    uint32_t segments = test_be16(data + table + 6) / 2;
    size_t end_base = table + 14;
    size_t start_base = end_base + segments * 2 + 2;
    size_t delta_base = start_base + segments * 2;
    for (uint32_t i = 0; i < segments; i++) {
        uint32_t start = test_be16(data + start_base + i * 2);
        uint32_t end = test_be16(data + end_base + i * 2);
        if (codepoint < start || codepoint > end) continue;
        if (test_be16(data + delta_base + i * 2 + segments * 2) != 0)
            return 0;
        test_put_be16(data + delta_base + i * 2, delta);
        return 1;
    }
    return 0;
}

static int test_patch_format4_range_delta(uint8_t* data, uint32_t codepoint,
                                          uint16_t delta) {
    size_t table = test_selected_cmap_offset(data);
    if (!table || test_be16(data + table) != 4) return 0;
    uint32_t segments = test_be16(data + table + 6) / 2;
    size_t end_base = table + 14;
    size_t start_base = end_base + segments * 2 + 2;
    size_t delta_base = start_base + segments * 2;
    size_t range_base = delta_base + segments * 2;
    for (uint32_t i = 0; i < segments; i++) {
        uint32_t start = test_be16(data + start_base + i * 2);
        uint32_t end = test_be16(data + end_base + i * 2);
        if (codepoint < start || codepoint > end ||
            !test_be16(data + range_base + i * 2))
            continue;
        test_put_be16(data + delta_base + i * 2, delta);
        return 1;
    }
    return 0;
}

static uint16_t test_font_num_glyphs(const uint8_t* data) {
    size_t maxp = test_font_table_offset(data, "maxp");
    return maxp ? test_be16(data + maxp + 4) : 0;
}

static uint8_t* load_font_file(const char* path, size_t* size_out) {
    FILE* file = fopen(path, "rb");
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

static uint8_t* load_test_font(size_t* size_out) {
    return load_font_file("vendor/dotnetanywhere/dna/Fonts/verdana.ttf",
                          size_out);
}

static int ttf_texts_match(const gk_ttf_font_t* font,
                           const char* first, const char* second) {
    enum { MATCH_W = 220, MATCH_H = 80, MATCH_N = MATCH_W * MATCH_H };
    uint32_t* first_pixels = (uint32_t*)calloc(MATCH_N, sizeof(uint32_t));
    uint32_t* second_pixels = (uint32_t*)calloc(MATCH_N, sizeof(uint32_t));
    if (!first_pixels || !second_pixels) {
        free(first_pixels);
        free(second_pixels);
        return 0;
    }
    gk_canvas_t canvas;
    int ok = gk_canvas_init(&canvas, MATCH_W, MATCH_H, MATCH_W,
                            first_pixels, MATCH_N) == 0 &&
             gk_canvas_draw_ttf_text(&canvas, font, 2, 2, 20.0f,
                                     first, 0xFFFFFFFFu) == 0 &&
             gk_canvas_init(&canvas, MATCH_W, MATCH_H, MATCH_W,
                            second_pixels, MATCH_N) == 0 &&
             gk_canvas_draw_ttf_text(&canvas, font, 2, 2, 20.0f,
                                     second, 0xFFFFFFFFu) == 0 &&
             memcmp(first_pixels, second_pixels,
                    MATCH_N * sizeof(uint32_t)) == 0;
    free(first_pixels);
    free(second_pixels);
    return ok;
}

static void test_checked_font_file(const char* path) {
    size_t size = 0;
    uint8_t* data = load_font_file(path, &size);
    CHECK(data != 0);
    if (!data) return;
    CHECK(gk_ttf_validate(data, size, 0) == 0);
    CHECK(gk_ttf_validate(0, size, 0) == -GK_ERR_INVAL);
    CHECK(gk_ttf_validate(data, 11, 0) == -GK_ERR_INVAL);
    CHECK(gk_ttf_validate(data, size, 1) == -GK_ERR_INVAL);
    gk_ttf_font_t checked;
    memset(&checked, 0, sizeof(checked));
    CHECK(gk_ttf_init_checked(&checked, data, size) == 0);
    uint32_t width = 0;
    CHECK(gk_ttf_measure_text_utf8(&checked, 16.0f, "Checked text", 12,
                                   &width) == 0);
    CHECK(width > 0);
    CHECK(gk_ttf_validate(data, size / 2u, 0) == -GK_ERR_INVAL);
    uint8_t* corrupt = (uint8_t*)malloc(size);
    CHECK(corrupt != 0);
    if (corrupt) {
        memcpy(corrupt, data, size);
        corrupt[0] ^= 1u;
        CHECK(gk_ttf_validate(corrupt, size, 0) == -GK_ERR_INVAL);
        memcpy(corrupt, data, size);
        size_t head = test_font_table_offset(corrupt, "head");
        CHECK(head != 0);
        if (head) {
            test_put_be16(corrupt + head + 50, 2);
            CHECK(gk_ttf_validate(corrupt, size, 0) == -GK_ERR_INVAL);
        }
        memcpy(corrupt, data, size);
        size_t maxp = test_font_table_offset(corrupt, "maxp");
        CHECK(maxp != 0);
        if (maxp) {
            test_put_be16(corrupt + maxp + 4, 0);
            CHECK(gk_ttf_validate(corrupt, size, 0) == -GK_ERR_INVAL);
            gk_ttf_font_t rejected;
            memset(&rejected, 0, sizeof(rejected));
            CHECK(gk_ttf_init_checked(&rejected, corrupt, size) ==
                  -GK_ERR_INVAL);
        }
        free(corrupt);
    }
    free(data);
}

static void test_canvas_truetype(void) {
    size_t font_size = 0;
    uint8_t* font_data = load_test_font(&font_size);
    CHECK(font_data != 0);
    if (!font_data) return;

    gk_ttf_font_t font;
    memset(&font, 0, sizeof(font));
    CHECK(gk_ttf_init(0, font_data, font_size) == -GK_ERR_INVAL);
    CHECK(gk_ttf_init(&font, font_data, 0) == -GK_ERR_INVAL);
    CHECK(gk_ttf_init(&font, font_data, 11) == -GK_ERR_INVAL);
    CHECK(gk_ttf_init(&font, font_data, font_size) == 0);
    CHECK(gk_ttf_init_index(&font, font_data, font_size, 200) == -GK_ERR_INVAL);
    CHECK(gk_ttf_init(&font, font_data, font_size) == 0);
    CHECK(gk_ttf_validate(0, font_size, 0) == -GK_ERR_INVAL);
    CHECK(gk_ttf_validate(font_data, 11, 0) == -GK_ERR_INVAL);
    CHECK(gk_ttf_validate(font_data, font_size, 200) == -GK_ERR_INVAL);
    CHECK(gk_ttf_validate(font_data, font_size, 0) == 0);
    gk_ttf_font_t checked_font;
    memset(&checked_font, 0, sizeof(checked_font));
    CHECK(gk_ttf_init_checked(&checked_font, font_data, font_size) == 0);

    uint8_t* bad_cmap = (uint8_t*)malloc(font_size);
    CHECK(bad_cmap != 0);
    if (bad_cmap) {
        memcpy(bad_cmap, font_data, font_size);
        CHECK(test_patch_format4_delta(bad_cmap, 'A', 1000) == 1);
        CHECK(gk_ttf_validate(bad_cmap, font_size, 0) == -GK_ERR_INVAL);
        gk_ttf_font_t rejected;
        memset(&rejected, 0, sizeof(rejected));
        CHECK(gk_ttf_init_checked(&rejected, bad_cmap, font_size) ==
              -GK_ERR_INVAL);
        gk_ttf_font_t unchecked_bad;
        memset(&unchecked_bad, 0, sizeof(unchecked_bad));
        CHECK(gk_ttf_init(&unchecked_bad, bad_cmap, font_size) == 0);
        static const char max_codepoint[] = "\xF4\x8F\xBF\xBF";
        uint32_t bad_a_width = 0, bad_fallback_width = 0;
        CHECK(gk_ttf_measure_text_utf8(&unchecked_bad, 20.0f, "A", 1,
                                       &bad_a_width) == 0);
        CHECK(gk_ttf_measure_text_utf8(&unchecked_bad, 20.0f, max_codepoint,
                                       sizeof(max_codepoint) - 1,
                                       &bad_fallback_width) == 0);
        CHECK(bad_a_width == bad_fallback_width);
        CHECK(ttf_texts_match(&unchecked_bad, "A", max_codepoint));

        // idRangeOffset entries apply idDelta after reading the glyph array.
        // Validation must reject the post-delta out-of-range glyph ID, not
        // mistakenly validate only the stored pre-delta value.
        memcpy(bad_cmap, font_data, font_size);
        uint16_t num_glyphs = test_font_num_glyphs(bad_cmap);
        CHECK(num_glyphs != 0);
        CHECK(test_patch_format4_range_delta(bad_cmap, 160, num_glyphs) == 1);
        CHECK(gk_ttf_validate(bad_cmap, font_size, 0) == -GK_ERR_INVAL);
        free(bad_cmap);
    }

    uint32_t small_line = 0, large_line = 0;
    CHECK(gk_ttf_line_height(&font, 9.0f, &small_line) == 0);
    CHECK(gk_ttf_line_height(&font, 28.0f, &large_line) == 0);
    CHECK(small_line >= 9 && large_line > small_line);
    CHECK(gk_ttf_line_height(&font, 0.0f, &small_line) == -GK_ERR_INVAL);
    CHECK(gk_ttf_line_height(&font, 600.0f, &small_line) == -GK_ERR_INVAL);

    static const char unicode_text[] = "A\xCE\xB1\xD0\x96";
    uint32_t width = 0, ascii_width = 0;
    CHECK(gk_ttf_measure_text_utf8(&font, 20.0f, unicode_text,
                                   sizeof(unicode_text) - 1, &width) == 0);
    CHECK(gk_ttf_measure_text_utf8(&font, 20.0f, "A", 1,
                                   &ascii_width) == 0);
    CHECK(width > ascii_width);
    CHECK(gk_ttf_measure_text_utf8(&font, 20.0f, "A", 262145u,
                                   &ascii_width) == -GK_ERR_INVAL);
    uint32_t newline_width = 0;
    CHECK(gk_ttf_measure_text_utf8(&font, 20.0f, "longer\nx", 8,
                                   &newline_width) == 0);
    CHECK(newline_width < width + 80);

    enum { TTW = 160, TTH = 100, TTN = TTW * TTH };
    uint32_t* small = (uint32_t*)calloc(TTN, sizeof(uint32_t));
    uint32_t* large = (uint32_t*)calloc(TTN, sizeof(uint32_t));
    uint32_t* precomposed = (uint32_t*)calloc(TTN, sizeof(uint32_t));
    uint32_t* decomposed = (uint32_t*)calloc(TTN, sizeof(uint32_t));
    uint32_t* greek = (uint32_t*)calloc(TTN, sizeof(uint32_t));
    uint32_t* cyrillic = (uint32_t*)calloc(TTN, sizeof(uint32_t));
    CHECK(small && large && precomposed && decomposed && greek && cyrillic);
    if (small && large && precomposed && decomposed && greek && cyrillic) {
        gk_canvas_t canvas;
        CHECK(gk_canvas_init(&canvas, TTW, TTH, TTW, small, TTN) == 0);
        CHECK(gk_canvas_draw_ttf_text(&canvas, &font, 2, 2, 9.0f,
                                      unicode_text, 0xFFFFFFFFu) == 0);
        uint32_t small_ink = count_nonzero_pixels(small, TTN);
        CHECK(small_ink > 20);

        CHECK(gk_canvas_init(&canvas, TTW, TTH, TTW, large, TTN) == 0);
        CHECK(gk_canvas_draw_ttf_text(&canvas, &font, 2, 2, 28.0f,
                                      unicode_text, 0xFFFFFFFFu) == 0);
        uint32_t large_ink = count_nonzero_pixels(large, TTN);
        CHECK(large_ink > small_ink * 2u);

        CHECK(gk_canvas_init(&canvas, TTW, TTH, TTW, precomposed, TTN) == 0);
        CHECK(gk_canvas_draw_ttf_text(&canvas, &font, 2, 45, 20.0f,
                                      "caf\xC3\xA9", 0xFFFFFFFFu) == 0);
        CHECK(gk_canvas_init(&canvas, TTW, TTH, TTW, decomposed, TTN) == 0);
        CHECK(gk_canvas_draw_ttf_text(&canvas, &font, 2, 45, 20.0f,
                                      "cafe\xCC\x81", 0xFFFFFFFFu) == 0);
        CHECK(memcmp(precomposed, decomposed, TTN * sizeof(uint32_t)) == 0);
        gk_ttf_cache_clear();
        memset(decomposed, 0, TTN * sizeof(uint32_t));
        CHECK(gk_canvas_draw_ttf_text(&canvas, &font, 2, 45, 20.0f,
                                      "cafe\xCC\x81", 0xFFFFFFFFu) == 0);
        CHECK(memcmp(precomposed, decomposed, TTN * sizeof(uint32_t)) == 0);

        for (uint32_t i = 0; i < 80; i++) {
            float height = 9.0f + (float)i * 0.125f;
            CHECK(gk_canvas_draw_ttf_text(&canvas, &font, 2, 70, height,
                                          "x", 0xFFFFFFFFu) == 0);
        }
        memset(decomposed, 0, TTN * sizeof(uint32_t));
        CHECK(gk_canvas_draw_ttf_text(&canvas, &font, 2, 45, 20.0f,
                                      "cafe\xCC\x81", 0xFFFFFFFFu) == 0);
        CHECK(memcmp(precomposed, decomposed, TTN * sizeof(uint32_t)) == 0);
        memset(decomposed, 0, TTN * sizeof(uint32_t));
        CHECK(gk_canvas_draw_ttf_text(&canvas, &font, 2, 45, 20.0f,
                                      "cafe\xCC\x81", 0xFFFFFFFFu) == 0);
        CHECK(memcmp(precomposed, decomposed, TTN * sizeof(uint32_t)) == 0);

        memset(precomposed, 0, TTN * sizeof(uint32_t));
        memset(decomposed, 0, TTN * sizeof(uint32_t));
        CHECK(gk_canvas_init(&canvas, TTW, TTH, TTW, precomposed, TTN) == 0);
        CHECK(gk_canvas_draw_ttf_text(&canvas, &font, 2, 2, 20.0f,
                                      "q", 0xFFFFFFFFu) == 0);
        CHECK(gk_canvas_init(&canvas, TTW, TTH, TTW, decomposed, TTN) == 0);
        CHECK(gk_canvas_draw_ttf_text(&canvas, &font, 2, 2, 20.0f,
                                      "q\xCC\x81", 0xFFFFFFFFu) == 0);
        uint32_t base_ink = count_nonzero_pixels(precomposed, TTN);
        uint32_t combined_ink = count_nonzero_pixels(decomposed, TTN);
        int base_right = rightmost_nonzero_column(precomposed, TTW, TTH);
        int combined_right = rightmost_nonzero_column(decomposed, TTW, TTH);
        CHECK(base_ink > 20 && combined_ink > base_ink);
        CHECK(base_right > 0 && combined_right > 0);
        CHECK(combined_right <= base_right + 1);

        CHECK(gk_canvas_init(&canvas, TTW, TTH, TTW, greek, TTN) == 0);
        CHECK(gk_canvas_draw_ttf_text(&canvas, &font, 2, 2, 24.0f,
                                      "\xCE\xB1", 0xFFFFFFFFu) == 0);
        CHECK(gk_canvas_init(&canvas, TTW, TTH, TTW, cyrillic, TTN) == 0);
        CHECK(gk_canvas_draw_ttf_text(&canvas, &font, 2, 2, 24.0f,
                                      "\xD0\x96", 0xFFFFFFFFu) == 0);
        CHECK(count_nonzero_pixels(greek, TTN) > 20);
        CHECK(count_nonzero_pixels(cyrillic, TTN) > 20);
        CHECK(memcmp(greek, cyrillic, TTN * sizeof(uint32_t)) != 0);

        static const char malformed[] = {(char)0xFF, 'A', 0};
        CHECK(gk_canvas_draw_ttf_text(&canvas, &font, 2, 70, 12.0f,
                                      malformed, 0xFFFFFFFFu) == 0);
        CHECK(gk_canvas_draw_ttf_text(&canvas, &font, 2, 70, 0.0f,
                                      "A", 0xFFFFFFFFu) == -GK_ERR_INVAL);
    }

    CHECK(ttf_texts_match(&font, "fi", "\xEF\xAC\x81"));
    uint32_t fi_width = 0, ligature_width = 0;
    CHECK(gk_ttf_measure_text_utf8(&font, 20.0f, "fi", 2,
                                   &fi_width) == 0);
    CHECK(gk_ttf_measure_text_utf8(&font, 20.0f, "\xEF\xAC\x81", 3,
                                   &ligature_width) == 0);
    CHECK(fi_width == ligature_width);

    size_t arial_size = 0;
    uint8_t* arial_data = load_font_file(
        "vendor/dotnetanywhere/dna/Fonts/arial.ttf", &arial_size);
    CHECK(arial_data != 0);
    if (arial_data) {
        gk_ttf_font_t arial;
        memset(&arial, 0, sizeof(arial));
        CHECK(gk_ttf_init_checked(&arial, arial_data, arial_size) == 0);
        static const char arabic_logical[] = "x\xD8\xA8\xD8\xA8y";
        static const char arabic_visual[] =
            "x\xEF\xBA\x90\xE2\x80\x8E\xEF\xBA\x91y";
        CHECK(ttf_texts_match(&arial, arabic_logical, arabic_visual));

        gk_ttf_font_t chain[2];
        memset(chain, 0, sizeof(chain));
        CHECK(gk_ttf_init_checked(&chain[0], font_data, font_size) == 0);
        CHECK(gk_ttf_init_checked(&chain[1], arial_data, arial_size) == 0);
        static const char arabic_only[] = "\xD8\xA8\xD8\xA8";
        uint32_t chain_width = 0, arial_width = 0;
        CHECK(gk_ttf_measure_text_chain_utf8(chain, 2, 20.0f, arabic_only,
                                             sizeof(arabic_only) - 1,
                                             &chain_width) == 0);
        CHECK(gk_ttf_measure_text_utf8(&arial, 20.0f, arabic_only,
                                       sizeof(arabic_only) - 1,
                                       &arial_width) == 0);
        CHECK(chain_width == arial_width);
        CHECK(gk_ttf_measure_text_chain_utf8(0, 1, 20.0f, "A", 1,
                                             &chain_width) ==
              -GK_ERR_INVAL);
        CHECK(gk_ttf_measure_text_chain_utf8(chain, 0, 20.0f, "A", 1,
                                             &chain_width) ==
              -GK_ERR_INVAL);
        CHECK(gk_ttf_measure_text_chain_utf8(chain, 17, 20.0f, "A", 1,
                                             &chain_width) ==
              -GK_ERR_INVAL);

        uint32_t plain_width = 0, variation_width = 0;
        CHECK(gk_ttf_measure_text_utf8(&font, 20.0f, "A", 1,
                                       &plain_width) == 0);
        CHECK(gk_ttf_measure_text_utf8(&font, 20.0f, "A\xEF\xB8\x8F", 4,
                                       &variation_width) == 0);
        CHECK(plain_width == variation_width);
        free(arial_data);
    }
    free(small);
    free(large);
    free(precomposed);
    free(decomposed);
    free(greek);
    free(cyrillic);
    free(font_data);
    test_checked_font_file("vendor/dotnetanywhere/dna/Fonts/arial.ttf");
    test_checked_font_file("vendor/dotnetanywhere/dna/Fonts/tahoma.ttf");
}

int main(void) {
    test_abi();
    test_gui();
    test_canvas();
    test_canvas_ellipses();
    test_canvas_polygons();
    test_canvas_blit();
    test_canvas_scaled_blit();
    test_canvas_alpha();
    test_canvas_text();
    test_canvas_truetype();
    test_files();
    test_pipe_and_system();
    test_sockets();
    if (failures) {
        printf("sdk conformance: FAIL (%d failures)\n", failures);
        return 1;
    }
    printf("sdk conformance: PASS\n");
    return 0;
}
