// Gemini Studio: a small on-device C editor and build console.
#include <gemini/gemini.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/wait.h>
#include <signal.h>
#include <stdio.h>

#define SOURCE "/APPDATA/STUDIO.C"
#define BINARY "/APPDATA/STUDIO.ELF"
#define BUILD_LOG "/APPDATA/STBUILD.TXT"
#define RUN_LOG "/APPDATA/STRUN.TXT"
#define CAPACITY 16384
#define COLS 74
#define ROWS 20

static char source[CAPACITY], log_text[CAPACITY];
static unsigned length, cursor, log_length, first_row;
static int dirty, built, child = -1, running, log_view, confirm_reload, paused, debugging;
static char status[80] = "Ready";

static void trace(const char *s) {
    unsigned n = 0;
    while (s[n]) ++n;
    gk_write(1, s, n);
}

static void message(const char *s) {
    unsigned i = 0;
    while (s[i] && i + 1 < sizeof(status)) { status[i] = s[i]; ++i; }
    status[i] = 0;
}

static int read_file(const char *path, char *out, unsigned cap) {
    int fd = gk_open(path, GK_OPEN_READ);
    if (fd < 0) return -1;
    unsigned n = 0;
    while (n + 1 < cap) {
        int r = gk_read(fd, out + n, cap - n - 1);
        if (r < 0) { gk_close(fd); return -1; }
        if (!r) break;
        n += (unsigned)r;
    }
    char extra;
    int more = n + 1 == cap ? gk_read(fd, &extra, 1) : 0;
    gk_close(fd);
    if (more != 0) return -1;
    out[n] = 0;
    return (int)n;
}

static int load_source(void) {
    // Read into the log buffer first so a failed load preserves edits.
    int n = read_file(SOURCE, log_text, sizeof(log_text));
    if (n < 0) return -1;
    for (int i = 0; i <= n; ++i) source[i] = log_text[i];
    length = (unsigned)n; cursor = first_row = 0;
    dirty = built = confirm_reload = 0;
    return 0;
}

static int save_source(void) {
    int fd = gk_open(SOURCE, GK_OPEN_WRITE | GK_OPEN_CREATE | GK_OPEN_TRUNC);
    if (fd < 0) { message("Could not open source for writing"); return -1; }
    unsigned n = 0;
    while (n < length) {
        int r = gk_write(fd, source + n, length - n);
        if (r <= 0) break;
        n += (unsigned)r;
    }
    int closed = gk_close(fd);
    if (n != length || closed < 0) { message("Source save failed"); return -1; }
    dirty = 0; message("Source saved"); return 0;
}

static void load_log(void) {
    int n = read_file(running ? RUN_LOG : BUILD_LOG, log_text, sizeof(log_text));
    if (n < 0) { log_length = 0; log_text[0] = 0; }
    else log_length = (unsigned)n;
    (void)log_length;
}

static void launch(int run, int debug) {
    if (child >= 0) { message("A child process is still running"); return; }
    if (run && (!built || dirty)) { message("Build the current source first"); return; }
    if (!run) {
        built = 0;
        if (save_source() < 0) return;
    }
    int fd = gk_open(run ? RUN_LOG : BUILD_LOG,
                     GK_OPEN_WRITE | GK_OPEN_CREATE | GK_OPEN_TRUNC);
    if (fd < 0) { message("Could not open output log"); return; }
    debugging = debug;
    if (debug) child = gk_debug_spawn(BINARY, 0, -1, fd, fd);
    else child = spawn3(run ? BINARY : "/APPS/TCC.ELF",
                   run ? 0 : "-static /APPDATA/studio.c /APPS/GDEBUG.O -o /APPDATA/studio.elf", -1, fd, fd);
    gk_close(fd);
    if (child < 0) { message(run ? "Launch failed" : "Could not start TCC"); return; }
    running = run; log_view = 1; first_row = 0;
    message(run ? "Program running" : "Building with TCC");
}

static void poll_child(void) {
    if (child < 0) return;
    if (debugging) {
        gk_debug_info_t info;
        if (gk_debug_status(child, &info) == 0 && info.stopped) {
            if (!paused) { sprintf(status, "Line %u  %.30s = %d", info.line, info.name, info.value); trace("STUDIO:debug-stopped\n"); }
            paused = 1;
        }
    }
    int result = 0;
    int p = waitpid(child, &result, WNOHANG);
    if (!p) return;
    if (p < 0) message("Could not collect child status");
    else if (WIFSIGNALED(result)) {
        message("Child terminated by signal");
        if (!running) built = 0;
    } else if (WIFEXITED(result) && WEXITSTATUS(result) == 0) {
        message(running ? "Program exited successfully" : "Build succeeded");
        trace(running ? "STUDIO:run-ok\n" : "STUDIO:build-ok\n");
        if (!running) built = 1;
    } else {
        message(running ? "Program exited with error" : "Build failed; inspect output");
        if (!running) built = 0;
    }
    child = -1; paused = debugging = 0; load_log();
    if (!running && !built) trace("STUDIO:build-failed\n");
}

static unsigned line_start(unsigned pos) {
    while (pos && source[pos - 1] != '\n') --pos;
    return pos;
}
static unsigned line_end(unsigned pos) {
    while (pos < length && source[pos] != '\n') ++pos;
    return pos;
}
static void edit(char c) {
    if (c == '\b') {
        if (!cursor) return;
        for (unsigned i = cursor - 1; i < length; ++i) source[i] = source[i + 1];
        --cursor; --length;
    } else {
        if (length + 1 >= sizeof(source)) { message("Source buffer is full"); return; }
        for (unsigned i = length + 1; i > cursor; --i) source[i] = source[i - 1];
        source[cursor++] = c; ++length;
    }
    dirty = 1; built = 0; confirm_reload = 0;
}

static void key(char c) {
    if (c == 20) {                                      // Ctrl+T: debug run
        launch(1, 1);
        if (child >= 0) message("Debugging. Waiting for first checkpoint");
        return;
    }
    if (c == 12 && child >= 0 && debugging && paused) {
        if (gk_debug_resume(child, 1) == 0) { paused = 0; message("Stepping to next checkpoint"); }
        return;
    }
    if (c == 24 && child >= 0 && debugging && paused) {
        if (gk_debug_resume(child, 0) == 0) { paused = 0; message("Debug resumed"); }
        return;
    }
    if (c == 24 && child >= 0) {                        // Ctrl+X: pause/resume
        if (kill(child, paused ? SIGCONT : SIGSTOP) == 0) {
            paused = !paused;
            message(paused ? "Process paused" : "Process resumed");
        }
        return;
    }
    if (c == 17 && child >= 0) {                        // Ctrl+Q: stop
        if (kill(child, SIGKILL) == 0) message("Stopping child");
        return;
    }
    if (c == 19) { if (child < 0) save_source(); return; } // Ctrl+S
    if (c == 7) { launch(0, 0); return; }                    // Ctrl+G
    if (c == 18) { launch(1, 0); return; }                   // Ctrl+R
    if (c == 4) {                                       // Ctrl+D
        log_view = !log_view; first_row = 0;
        if (log_view && child < 0) load_log();
        return;
    }
    if (c == 15) {                                      // Ctrl+O
        if (child >= 0) return;
        if (dirty && !confirm_reload) {
            confirm_reload = 1; message("Unsaved edits. Ctrl+O again to discard"); return;
        }
        if (load_source() < 0) message("Could not load source");
        else message("Source loaded");
        log_view = 0; return;
    }
    if (log_view) {
        if (c == 16 && first_row) --first_row;            // Ctrl+P
        if (c == 14) ++first_row;                         // Ctrl+N
        return;
    }
    if (child >= 0) return;
    if (c == 1) cursor = line_start(cursor);              // Ctrl+A
    else if (c == 5) cursor = line_end(cursor);          // Ctrl+E
    else if (c == 2) { if (cursor) --cursor; }            // Ctrl+B
    else if (c == 6) { if (cursor < length) ++cursor; }   // Ctrl+F
    else if (c == 16 || c == 14) {
        unsigned start = line_start(cursor), col = cursor - start, next;
        if (c == 16) { if (!start) return; next = line_start(start - 1); }
        else { next = line_end(cursor); if (next == length) return; ++next; }
        unsigned end = line_end(next);
        cursor = next + (col < end - next ? col : end - next);
    } else if (c == '\r') edit('\n');
    else if (c == '\n' || c == '\b' || c == '\t' || (c >= 32 && c <= 126)) edit(c);
}

static void draw(gk_win_t win) {
    gk_fill_rect(win, 0, 0, 640, 420, 0x172536);
    gk_draw_string(win, 10, 8, "Gemini Studio | Ctrl+S Save  G Build  R Run  D Output  O Reload", 0xffffff);
    const char *text = log_view ? log_text : source;
    unsigned n = log_view ? log_length : length;
    unsigned row = 0, col = 0, cursor_row = 0;
    for (unsigned i = 0; !log_view && i < cursor; ++i) if (text[i] == '\n') ++cursor_row;
    if (!log_view) {
        if (cursor_row < first_row) first_row = cursor_row;
        if (cursor_row >= first_row + ROWS) first_row = cursor_row - ROWS + 1;
    }
    char line[COLS + 1];
    for (unsigned i = 0; i <= n && row < first_row + ROWS; ++i) {
        char c = text[i];
        if (c == '\n' || i == n) {
            if (row >= first_row) {
                line[col] = 0;
                gk_draw_string(win, 12, 32 + (row - first_row) * 16, line, 0xdce8f4);
            }
            ++row; col = 0;
        } else if (col < COLS) line[col++] = c == '\t' ? ' ' : c;
    }
    if (!log_view && cursor_row >= first_row && cursor_row < first_row + ROWS) {
        unsigned x = cursor - line_start(cursor);
        if (x < COLS) gk_fill_rect(win, 12 + x * 8, 44 + (cursor_row - first_row) * 16, 7, 2, 0x65d6a5);
    }
    gk_draw_string(win, 10, 362, log_view ? "Output | T debug  L step  X resume  Q stop" :
                   "Ctrl+A/E line ends  B/F move  P/N lines", 0x91bde6);
    gk_draw_string(win, 10, 390, status, 0xffdb88);
}

int main(void) {
    static const char initial[] = "#include <gdebug.h>\nint main(void) {\n    int value = 42;\n    DEBUG_BREAK(\"value\", value);\n    return 0;\n}\n";
    if (load_source() < 0) {
        // Avoid replacing an existing source if it could not be loaded.
        int fd = gk_open(SOURCE, GK_OPEN_READ);
        if (fd >= 0) { gk_close(fd); message("Source too large or unreadable"); return 1; }
        while (initial[length]) { source[length] = initial[length]; ++length; }
        source[length] = 0; dirty = 1;
    }
    gk_win_t win = gk_win_create(40, 50, 640, 420, "Gemini Studio");
    if (!win) return 1;
    trace("STUDIO:ready\n");
    draw(win);
    for (;;) {
        int old_child = child;
        poll_child();
        gk_event_t ev;
        int changed = old_child != child;
        while (gk_poll_event(win, &ev) > 0) {
            if (ev.type == GK_EVT_KEY) { key((char)ev.d0); changed = 1; }
        }
        if (changed) draw(win);
        gk_sleep_ms(50);
    }
}
