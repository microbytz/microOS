// notes.c — persistent scratch pad: proof that apps can read/write files.
// Loads /APPDATA/NOTES.TXT at start (creating it if needed), lets you edit a
// single text buffer, saves it on ESC and exits. Relaunch to see your text.

#include "gemini_app.h"

#define NOTE_MAX 2000
#define COLS     54   // chars per wrapped row

static char note[NOTE_MAX + 1];
static int  nlen = 0;

static void redraw(win_t win) {
    win_fill_rect(win, 0, 0, 520, 300, 0x00F4F0E8);
    win_draw_string(win, 16, 12, "ScratchPad - type to edit, ESC saves+exits", 0x00404040);
    // Wrapped content
    for (int i = 0; i < nlen; i += COLS) {
        int row = i / COLS;
        if (row >= 13) break;
        char line[COLS + 1];
        int j = 0;
        while (j < COLS && i + j < nlen) { line[j] = note[i + j]; j++; }
        line[j] = 0;
        win_draw_string(win, 16, 44 + row * 18, line, 0x00000000);
    }
    // Cursor block at end
    int row = nlen / COLS, col = nlen % COLS;
    if (row < 13) win_fill_rect(win, 16 + col * 8, 44 + row * 18, 8, 14, 0x00000088);
}

void app_main(void) {
    win_t win = win_create(160, 140, 540, 330, "ScratchPad (persistent)");
    if (!win) sys_exit(1);

    fd_t fd = fs_open("/APPDATA/NOTES.TXT", 1, 4096);
    if (fd) {
        int r = fs_read(fd, note, NOTE_MAX, 0);
        if (r > 0) nlen = r;
    }
    redraw(win);

    for (;;) {
        app_event_t ev;
        while (poll_event(win, &ev) == 1) {
            if (ev.type != APP_EVT_KEY) continue;
            char c = (char)ev.d0;
            if (c == 27) {
                if (fd) fs_write(fd, note, (uint32_t)nlen, 0);
                sys_exit(0);
            } else if (c == '\b') {
                if (nlen > 0) nlen--;
            } else if (c >= 32 && c < 127 && nlen < NOTE_MAX) {
                note[nlen++] = c;
            }
            redraw(win);
        }
        sys_yield();
    }
}
