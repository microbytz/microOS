// Sample Gemini OS third-party app: a window that draws text, idles, exits.
#include "gemini_app.h"

void app_main(void) {
    win_t win = win_create(140, 140, 400, 220, "HelloApp (ring-3)");
    if (!win) {
        sys_exit(1);
    }

    win_fill_rect(win, 0, 0, 400, 220, 0x001E1E28);
    win_draw_string(win, 20, 40, "Hello from a 3rd-party app!", 0x0000FF00);
    win_draw_string(win, 20, 60, "Running in ring-3 userspace", 0x00FFFFFF);
    win_draw_string(win, 20, 80, "via /APPS/*.GEXE + int 0x80", 0x00FFFFFF);
    win_draw_string(win, 20, 110, "This window closes in ~8s", 0x00AAAA00);

    // Keep the window visible for a while, then exit cleanly.
    for (int i = 0; i < 80; i++) {
        sys_sleep(5);   // ~50ms per tick
    }
    sys_exit(0);
}
