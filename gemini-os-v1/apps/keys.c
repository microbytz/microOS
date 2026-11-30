// Input Test app: echoes keyboard keys and mouse clicks into a window.
// Verifies SYS_INPUT_POLL routing and the app heap (app_malloc).
#include "gemini_app.h"

static void redraw_static(win_t win, int w, int h, int heap_ok) {
    win_fill_rect(win, 0, 0, w, h, 0x00102030);
    win_draw_string(win, 16, 16, "Type keys - they appear below.", 0x00FFFFFF);
    win_draw_string(win, 16, 36, "Click inside to draw markers.", 0x00FFFFFF);
    win_draw_string(win, 16, 56, heap_ok ? "HEAP: OK" : "HEAP: FAIL",
                    heap_ok ? 0x0000FF00u : 0x00FF0000u);
    win_draw_string(win, 16, 76, "ESC exits.", 0x00AAAAAA);
}

void app_main(void) {
    win_t win = win_create(190, 170, 440, 250, "InputTest (ring-3)");
    if (!win) sys_exit(1);

    // Heap smoke test: allocate, write, read back.
    char* heap_test = (char*)app_malloc(64);
    int heap_ok = 0;
    if (heap_test) {
        heap_test[0] = 'A'; heap_test[1] = 0;
        heap_ok = (heap_test[0] == 'A');
    }

    redraw_static(win, 440, 250, heap_ok);

    char line[40];
    int n = 0;
    line[0] = 0;

    for (;;) {   // runs until ESC/q arrives via the input event queue
        app_event_t ev;
        while (poll_event(win, &ev) == 1) {
            if (ev.type == APP_EVT_KEY) {
                char c = (char)ev.d0;
                if (c == 27 || c == 'q') { app_free(heap_test); sys_exit(0); }
                if (n < 30 && c >= 32 && c < 127) {
                    line[n++] = c;
                    line[n] = 0;
                    win_fill_rect(win, 16, 110, 400, 20, 0x00000000);
                    win_draw_string(win, 16, 110, line, 0x00FFFF00);
                }
            } else if (ev.type == APP_EVT_MOUSE_CLICK) {
                win_fill_rect(win, (int)ev.d0, (int)ev.d1, 12, 12, 0x00FF00FF);
                win_draw_string(win, (int)ev.d0 + 14, (int)ev.d1 + 2, "click", 0x00FF00FF);
            } else if (ev.type == APP_EVT_RESIZE) {
                redraw_static(win, (int)ev.d0, (int)ev.d1, heap_ok);
                n = 0; line[0] = 0;
            }
        }
        sys_sleep(5);
    }
    app_free(heap_test);
    sys_exit(0);
}
