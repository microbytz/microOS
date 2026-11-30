// spin.c — preemption test: a ring-3 app that NEVER yields or sleeps.
// If the scheduler is preemptive, the OS stays responsive and this window
// keeps counting. Without preemption this app would freeze the whole OS.

#include "gemini_app.h"

static void u32_to_str(uint32_t v, char* out) {
    char tmp[16]; int i = 0;
    if (!v) { out[0] = '0'; out[1] = 0; return; }
    while (v) { tmp[i++] = '0' + (v % 10); v /= 10; }
    int j = 0;
    while (i) out[j++] = tmp[--i];
    out[j] = 0;
}

void app_main(void) {
    win_t win = win_create(320, 90, 400, 260, "SpinTest (never yields)");
    if (!win) sys_exit(1);

    win_fill_rect(win, 0, 0, 400, 260, 0x00101820);
    win_draw_string(win, 16, 16, "I loop forever and never yield.", 0x00FFFFFF);
    win_draw_string(win, 16, 36, "OS stays alive = preemption works.", 0x00FFFFFF);
    win_draw_string(win, 16, 56, "iterations (x16M):", 0x00A0A0FF);

    uint32_t i = 0;
    char buf[24];
    for (;;) {
        i++;
        if ((i & 0xFFFFFF) == 0) {
            u32_to_str(i >> 24, buf);
            win_fill_rect(win, 16, 72, 200, 16, 0x00101820);
            win_draw_string(win, 16, 72, buf, 0x0000FF88);
        }
    }
}
