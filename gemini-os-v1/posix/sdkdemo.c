#include <gemini/gemini.h>

// A small end-to-end SDK 1.3 example. Writes only inside the app data directory.
static void sdkdemo_mark(const char* text) {
    gk_puts(text);
    { char nl[2]; nl[0] = 10; nl[1] = 0; gk_puts(nl); }
}

int main(void) {
    static const char message[] = "Hello from Gemini SDK 1.3!\n";
    static const char passed[] = "SDKDEMO:passed\n";
    static const char failed[] = "SDKDEMO:FAIL\n";
    char buffer[sizeof(message)];
    sdkdemo_mark("SDKDEMO:start");
    uint32_t abi = (uint32_t)gk_abi_version();
    if (gk_abi_version_major(abi) != GEMINI_ABI_VERSION_MAJOR ||
        gk_abi_version_minor(abi) != GEMINI_ABI_VERSION_MINOR) goto fail;
    if (!gk_has_capability(GK_CAP_GUI_CORE | GK_CAP_GUI_BLIT |
                           GK_CAP_GUI_READBACK | GK_CAP_FILE_IO |
                           GK_CAP_PROCESS_SPAWN | GK_CAP_RTC |
                           GK_CAP_INPUT_MOUSE_EXTENDED)) goto fail;
    if (gk_capabilities(GEMINI_ABI_CAPABILITY_WORDS) != -(int32_t)GK_ERR_INVAL) goto fail;
    sdkdemo_mark("SDKDEMO:abi");
    int32_t fd = gk_open("/APPDATA/SDKDEMO.TXT", GK_OPEN_WRITE | GK_OPEN_CREATE | GK_OPEN_TRUNC);
    if (fd < 0) goto fail;
    int32_t written = gk_write(fd, message, sizeof(message) - 1);
    gk_close(fd);
    if (written != sizeof(message) - 1) goto fail;
    fd = gk_open("/APPDATA/SDKDEMO.TXT", GK_OPEN_READ);
    if (fd < 0) goto fail;
    if (gk_seek(fd, 0, GK_SEEK_SET) < 0) { gk_close(fd); goto fail; }
    int32_t count = gk_read(fd, buffer, sizeof(buffer));
    gk_close(fd);
    if (count != sizeof(message) - 1) goto fail;
    for (uint32_t i = 0; i < sizeof(message) - 1; ++i)
        if (buffer[i] != message[i]) goto fail;

    sdkdemo_mark("SDKDEMO:file");
    fd = gk_socket(GK_SOCK_STREAM);
    if (fd == -GK_ERR_PERM) {
        sdkdemo_mark("SDKDEMO:socket-denied");
    } else {
        if (fd < 0) goto fail;
        gk_close(fd);
        sdkdemo_mark("SDKDEMO:socket");
    }

    gk_win_t win = gk_win_create_content(80, 80, 320, 160, "Gemini SDK");
    if (!win) goto fail;
    gk_fill_rect(win, 0, 0, 320, 160, 0x20344au);
    sdkdemo_mark("SDKDEMO:window");
    static const uint32_t pixels[4] = {0x44cc88u, 0x88cc44u, 0x88cc44u, 0x44cc88u};
    if (gk_blit(win, 12, 64, 2, 2, pixels) < 0) goto fail;
    uint32_t readback[4] = {0, 0, 0, 0};
    if (gk_read_pixels(win, 12, 64, 2, 2, readback) < 0) goto fail;
    for (uint32_t i = 0; i < 4; ++i)
        if ((readback[i] & 0xffffffu) != pixels[i]) goto fail;
    if (gk_win_set_title(win, "Gemini SDK 1.3") < 0) goto fail;
    sdkdemo_mark("SDKDEMO:pixels");
    static uint32_t canvas_pixels[64 * 32];
    gk_canvas_t canvas;
    if (gk_canvas_init(&canvas, 64, 32, 64, canvas_pixels,
                       sizeof(canvas_pixels) / sizeof(canvas_pixels[0])) < 0) goto fail;
    gk_canvas_clear(&canvas, 0x102030u);
    gk_canvas_fill_rect(&canvas, 4, 4, 56, 24, 0x16846Bu);
    gk_canvas_draw_rect(&canvas, 0, 0, 64, 32, 0xFFFFFFu);
    gk_canvas_draw_line(&canvas, 0, 31, 63, 0, 0xF0C040u);
    if (gk_canvas_present(&canvas, win, 220, 70) < 0) goto fail;
    uint32_t canvas_sample = 0;
    if (gk_read_pixels(win, 225, 76, 1, 1, &canvas_sample) < 0 ||
        (canvas_sample & 0xffffffu) != 0x16846Bu) goto fail;
    sdkdemo_mark("SDKDEMO:canvas");
    gk_draw_string(win, 12, 20, "Gemini SDK 1.3", 0xffffffu);
    gk_draw_string(win, 12, 40, "Press a key to finish", 0xffffffu);
    // Keep the demo visible briefly, then release the window on process exit.
    uint32_t start = gk_ticks();
    while ((uint32_t)(gk_ticks() - start) < 55u) {
        gk_event_t event;
        if (gk_poll_event(win, &event) > 0 && event.type == GK_EVT_KEY) break;
        gk_sleep_ms(50);
    }
    gk_write(1, passed, sizeof(passed) - 1);
    return 0;
fail:
    gk_write(1, failed, sizeof(failed) - 1);
    return 1;
}
