// TASKS.GEXE — taskwarrior-style task manager for Gemini OS.
// Window shows the task list; bottom line is a command prompt:
//   add <text>  |  done <n>  |  del <n>  |  clear  |  save
// Up/Down scrolls. ESC saves and exits. Persists to /APPDATA/TASKS.DAT
// with per-task creation timestamps via SYS_RTC_TIME.

#include "gemini_app.h"

#define MAX_TASKS   32
#define TASK_TEXT   44
#define TASKS_PATH  "/APPDATA/TASKS.DAT"

#define COL_BG      0xFF1E1E2E
#define COL_TEXT    0xFFCDD6F4
#define COL_DONE    0xFF6C7086
#define COL_DIM     0xFF7F849C
#define COL_INPUT   0xFFA6E3A1
#define COL_HDR     0xFF89B4FA

typedef struct {
    uint8_t  done;
    uint8_t  _pad[3];
    uint32_t epoch;         // creation time, seconds
    char     text[TASK_TEXT];
} task_t;

static task_t  tasks[MAX_TASKS];
static int     ntasks;
static int     scroll;              // first visible task row
static app_readline_t rl;
static rtc_time_t now;
static char    status[64];
static win_t   win;
static int     list_rows;

// ---------- persistence ----------
// Format: 'TASK' + u32 count + count * task_t
static void tasks_load(void) {
    fd_t fd = fs_open(TASKS_PATH, 0, 0);
    if (!fd) return;
    uint8_t hdr[8];
    if (fs_read(fd, hdr, 8, 0) == 8 &&
        hdr[0] == 'T' && hdr[1] == 'A' && hdr[2] == 'S' && hdr[3] == 'K') {
        uint32_t cnt = hdr[4] | ((uint32_t)hdr[5] << 8);
        if (cnt > MAX_TASKS) cnt = MAX_TASKS;
        int got = fs_read(fd, tasks, cnt * sizeof(task_t), 8);
        ntasks = got / (int)sizeof(task_t);
    }
}

static int tasks_save(void) {
    fd_t fd = fs_open(TASKS_PATH, 1, 0);
    if (!fd) return -1;
    uint8_t hdr[8] = { 'T','A','S','K',
                       (uint8_t)ntasks, (uint8_t)(ntasks >> 8), 0, 0 };
    fs_write(fd, hdr, 8, 0);
    if (ntasks) fs_write(fd, tasks, (uint32_t)ntasks * sizeof(task_t), 8);
    return 0;
}

// ---------- commands ----------
static void set_status(const char* s) { int i = 0; while (s[i] && i < 63) { status[i] = s[i]; i++; } status[i] = 0; }

static void run_cmd(const char* s) {
    while (*s == ' ') s++;
    if (!app_strncmp(s, "add ", 4)) {
        if (ntasks >= MAX_TASKS) { set_status("list full"); return; }
        task_t* t = &tasks[ntasks++];
        t->done = 0;
        t->epoch = now.epoch;
        int i = 0;
        while (s[4 + i] && i < TASK_TEXT - 1) { t->text[i] = s[4 + i]; i++; }
        t->text[i] = 0;
        set_status("added");
    } else if (!app_strncmp(s, "done ", 5)) {
        int n = app_atoi(s + 5) - 1;
        if (n >= 0 && n < ntasks) { tasks[n].done = 1; set_status("done"); }
        else set_status("no such task");
    } else if (!app_strncmp(s, "del ", 4)) {
        int n = app_atoi(s + 4) - 1;
        if (n >= 0 && n < ntasks) {
            for (int i = n; i < ntasks - 1; i++) tasks[i] = tasks[i + 1];
            ntasks--;
            if (scroll > ntasks) scroll = ntasks;
            set_status("deleted");
        } else set_status("no such task");
    } else if (!app_strcmp(s, "clear")) {
        int w = 0;
        for (int i = 0; i < ntasks; i++)
            if (!tasks[i].done) tasks[w++] = tasks[i];
        ntasks = w;
        set_status("cleared done");
    } else if (!app_strcmp(s, "save")) {
        set_status(tasks_save() == 0 ? "saved" : "save FAILED");
        return;
    } else if (!s[0]) {
        return;
    } else {
        set_status("unknown: add/done/del/clear/save");
        return;
    }
    set_status(tasks_save() == 0 ? "saved" : "save FAILED");   // autosave on change
}

// ---------- rendering ----------
static void task_line(int i, char* out) {
    char* p = out;
    p = app_u32_to_str((uint32_t)(i + 1), p);
    *p++ = '.'; *p++ = ' ';
    *p++ = '['; *p++ = tasks[i].done ? 'x' : ' '; *p++ = ']'; *p++ = ' ';
    int j = 0;
    while (tasks[i].text[j] && p - out < 34) *p++ = tasks[i].text[j++];
    uint16_t y; uint8_t m, d;
    rtc_epoch_to_date(tasks[i].epoch, &y, &m, &d);
    *p++ = ' '; *p++ = '(';
    if (m < 10) *p++ = '0';
    p = app_u32_to_str(m, p);
    *p++ = '-';
    if (d < 10) *p++ = '0';
    p = app_u32_to_str(d, p);
    *p++ = ')';
    *p = 0;
}

static void render(void) {
    win_fill_rect(win, 0, 0, 456, 336, COL_BG);

    // header
    char hdr[64];
    char* p = hdr;
    app_strcpy(p, "TASKS  —  ");
    p += app_strlen(p);
    int pend = 0;
    for (int i = 0; i < ntasks; i++) if (!tasks[i].done) pend++;
    p = app_u32_to_str((uint32_t)pend, p);
    app_strcpy(p, " pending");
    win_draw_string(win, 8, 4, hdr, COL_HDR);
    win_draw_string(win, 8, 15, "add <txt> | done <n> | del <n> | clear | save | ESC=quit",
                    COL_DIM);

    // list
    for (int r = 0; r < list_rows; r++) {
        int i = scroll + r;
        if (i >= ntasks) break;
        char line[64];
        task_line(i, line);
        win_draw_string(win, 8, 30 + r * 10, line,
                        tasks[i].done ? COL_DONE : COL_TEXT);
    }
    if (!ntasks)
        win_draw_string(win, 8, 30, "no tasks yet — try: add buy milk", COL_DIM);

    // command line
    int cy = 30 + (list_rows + 1) * 10;
    win_draw_string(win, 8, cy, "> ", COL_INPUT);
    win_draw_string(win, 22, cy, rl.buf, COL_INPUT);
    win_fill_rect(win, 22 + rl.len * 8, cy, 7, 9, COL_INPUT);   // cursor

    if (status[0]) win_draw_string(win, 8, cy + 14, status, COL_DIM);
}

int app_main(void) {
    win = win_create(60, 40, 460, 360, "TASKS");
    if (!win) sys_exit(1);
    list_rows = (336 - 60) / 10;   // rows between header and prompt
    rl_init(&rl);
    tasks_load();
    rtc_read(&now);
    status[0] = 0;

    int dirty = 1;
    for (;;) {
        app_event_t ev;
        while (poll_event(win, &ev) == 1) {
            if (ev.type != APP_EVT_KEY) continue;
            uint32_t c = ev.d0;
            if (c == 0x1B) {
                // Arrow keys arrive as ESC [ X — peek to distinguish.
                app_event_t n1;
                if (poll_event(win, &n1) == 1 && n1.type == APP_EVT_KEY &&
                    n1.d0 == '[') {
                    app_event_t n2;
                    if (poll_event(win, &n2) == 1 && n2.type == APP_EVT_KEY) {
                        if (n2.d0 == 'A' && scroll > 0) scroll--;
                        if (n2.d0 == 'B' && scroll + list_rows < ntasks) scroll++;
                    }
                } else {
                    tasks_save();
                    sys_exit(0);
                }
                dirty = 1;
                continue;
            }
            if (rl_key(&rl, c)) {
                run_cmd(rl.buf);
                rl.len = 0; rl.buf[0] = 0;
                rtc_read(&now);
            }
            dirty = 1;
        }
        if (dirty) { render(); dirty = 0; }
        sys_yield();
    }
}
