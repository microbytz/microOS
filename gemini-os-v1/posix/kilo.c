// kilo.c — tiny full-screen text editor for Gemini OS.
// Port of the classic kilo (antirez) cut to this libc/console:
//   * VT100 output via ESC[H / J / K cursor ops (handled by the kernel console)
//   * raw stdin (the console delivers per-key bytes already)
//   * arrows: ESC[A/B/C/D decoded here, plus Ctrl-B/F/P/N fallbacks
//   * Ctrl-Q quit, Ctrl-S save
// Screen size: defaults to 63x24 (fits both the 63x33 app-console window and
// the 80x30 terminal); override with COLUMNS / LINES env vars.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <termios.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

#define CTRL(k) ((k) & 0x1f)
#define ABUF_INIT {NULL, 0}

typedef struct { char *buf; int len; } abuf;
static void ab_append(abuf *a, const char *s, int len) {
    char *nb = realloc(a->buf, a->len + len);
    if (!nb) return;
    memcpy(nb + a->len, s, len);
    a->buf = nb; a->len += len;
}
static void ab_free(abuf *a) { free(a->buf); a->buf = NULL; a->len = 0; }

typedef struct { char *chars; int len; } erow;

static int cx, cy, rx;
static int rowoff, coloff;
static int screenrows = 24, screencols = 63;
static int numrows;
static erow *rows;
static int dirty;
static char *filename;
static char statusmsg[80];
static struct termios orig_termios;
static int raw_set;

enum keys { ARROW_LEFT=1000, ARROW_RIGHT, ARROW_UP, ARROW_DOWN, DEL_KEY, HOME_KEY, END_KEY, PAGE_UP, PAGE_DOWN };

static void die(const char *m) {
    write(1, "\x1b[2J\x1b[H", 7);
    write(2, m, strlen(m));
    exit(1);
}

static void disable_raw(void) {
    if (raw_set) { tcsetattr(0, 0 /*TCSAFLUSH*/, &orig_termios); raw_set = 0; }
}
static void enable_raw(void) {
    if (tcgetattr(0, &orig_termios) != -1) {
        struct termios raw = orig_termios;
        raw.c_iflag &= ~(0x0002 /*ICRNL*/ | 0x0010 /*IXON*/);
        raw.c_lflag &= ~(0x0001 /*ECHO*/ | 0x0002 /*ICANON*/ | 0x0040 /*IEXTEN*/ | 0x0008 /*ISIG*/);
        raw.c_cc[6 /*VMIN*/] = 1; raw.c_cc[5 /*VTIME*/] = 0;
        if (tcsetattr(0, 0, &raw) != -1) raw_set = 1;
    }
}

static int read_key(void) {
    char c;
    int n;
    while ((n = read(0, &c, 1)) <= 0) { if (n < 0 && errno != EAGAIN) die("read"); }
    if (c == '\x1b') {
        char seq[3];
        if (read(0, &seq[0], 1) != 1) return '\x1b';
        if (read(0, &seq[1], 1) != 1) return '\x1b';
        if (seq[0] == '[') {
            if (seq[1] >= '0' && seq[1] <= '9') {
                if (read(0, &seq[2], 1) != 1) return '\x1b';
                if (seq[2] == '~') {
                    switch (seq[1]) {
                        case '1': case '7': return HOME_KEY;
                        case '3': return DEL_KEY;
                        case '4': case '8': return END_KEY;
                        case '5': return PAGE_UP;
                        case '6': return PAGE_DOWN;
                    }
                }
            } else {
                switch (seq[1]) {
                    case 'A': return ARROW_UP;
                    case 'B': return ARROW_DOWN;
                    case 'C': return ARROW_RIGHT;
                    case 'D': return ARROW_LEFT;
                    case 'H': return HOME_KEY;
                    case 'F': return END_KEY;
                }
            }
        }
        return '\x1b';
    }
    return c;
}

static int row_rx(erow *r, int x) { return x; }

static void scroll(void) {
    rx = cx;
    if (cy < numrows) rx = row_rx(&rows[cy], cx);
    if (cy < rowoff) rowoff = cy;
    if (cy >= rowoff + screenrows) rowoff = cy - screenrows + 1;
    if (rx < coloff) coloff = rx;
    if (rx >= coloff + screencols) coloff = rx - screencols + 1;
}

static void draw_rows(abuf *a) {
    for (int y = 0; y < screenrows; y++) {
        int fr = y + rowoff;
        if (fr >= numrows) {
            if (numrows == 0 && y == screenrows / 3) {
                char w[80]; int wl = snprintf(w, sizeof(w), "Gemini kilo -- new file");
                if (wl > screencols) wl = screencols;
                int pad = (screencols - wl) / 2;
                while (pad-- > 0) ab_append(a, " ", 1);
                ab_append(a, w, wl);
            } else ab_append(a, "~", 1);
        } else {
            int len = rows[fr].len - coloff;
            if (len < 0) len = 0;
            if (len > screencols) len = screencols;
            ab_append(a, &rows[fr].chars[coloff], len);
        }
        ab_append(a, "\x1b[K", 3);
        ab_append(a, "\r\n", 2);
    }
}

static void draw_status(abuf *a) {
    ab_append(a, "\x1b[7m", 4);
    char st[80], right[80];
    int l = snprintf(st, sizeof(st), "%.20s - %d lines %s",
                     filename ? filename : "[no name]", numrows,
                     dirty ? "(modified)" : "");
    int r = snprintf(right, sizeof(right), "%d/%d", cy + 1, numrows);
    if (l > screencols) l = screencols;
    ab_append(a, st, l);
    while (l < screencols) {
        if (screencols - l == r) { ab_append(a, right, r); break; }
        ab_append(a, " ", 1); l++;
    }
    ab_append(a, "\x1b[m", 3);
    ab_append(a, "\r\n", 2);
    char msg[80]; int m = snprintf(msg, sizeof(msg), "%.60s", statusmsg);
    if (m > screencols) m = screencols;
    ab_append(a, msg, m);
    ab_append(a, "\x1b[K", 3);
}

static void refresh(void) {
    scroll();
    abuf a = ABUF_INIT;
    ab_append(&a, "\x1b[?25l", 6);
    ab_append(&a, "\x1b[H", 3);
    draw_rows(&a);
    draw_status(&a);
    char b[32]; int n = snprintf(b, sizeof(b), "\x1b[%d;%dH", cy - rowoff + 1, rx - coloff + 1);
    ab_append(&a, b, n);
    ab_append(&a, "\x1b[?25h", 6);
    write(1, a.buf, a.len);
    ab_free(&a);
}

static void set_status(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(statusmsg, sizeof(statusmsg), fmt, ap);
    va_end(ap);
}

static void row_insert_char(erow *r, int at, int c) {
    if (at < 0 || at > r->len) at = r->len;
    r->chars = realloc(r->chars, r->len + 2);
    memmove(&r->chars[at + 1], &r->chars[at], r->len - at + 1);
    r->len++;
    r->chars[at] = c;
    dirty = 1;
}
static void row_del_char(erow *r, int at) {
    if (at < 0 || at >= r->len) return;
    memmove(&r->chars[at], &r->chars[at + 1], r->len - at);
    r->len--;
    dirty = 1;
}
static void append_row(char *s, int len) {
    rows = realloc(rows, sizeof(erow) * (numrows + 1));
    rows[numrows].chars = malloc(len + 1);
    memcpy(rows[numrows].chars, s, len);
    rows[numrows].chars[len] = 0;
    rows[numrows].len = len;
    numrows++;
}
static void row_append_string(erow *r, char *s, int len) {
    r->chars = realloc(r->chars, r->len + len + 1);
    memcpy(&r->chars[r->len], s, len);
    r->len += len;
    r->chars[r->len] = 0;
    dirty = 1;
}
static void insert_nl(void) {
    if (cx == 0) { append_row("", 0); }
    else {
        erow *r = &rows[cy];
        rows = realloc(rows, sizeof(erow) * (numrows + 1));
        memmove(&rows[cy + 1], &rows[cy], sizeof(erow) * (numrows - cy));
        numrows++;
        r = &rows[cy];
        erow *nr = &rows[cy + 1];
        nr->len = r->len - cx;
        nr->chars = malloc(nr->len + 1);
        memcpy(nr->chars, &r->chars[cx], nr->len);
        nr->chars[nr->len] = 0;
        r->len = cx;
        r->chars = realloc(r->chars, r->len + 1);
        r->chars[r->len] = 0;
    }
    cy++; cx = 0; dirty = 1;
}
static void del_char(void) {
    if (cy == numrows) return;
    if (cx == 0 && cy == 0) return;
    erow *r = &rows[cy];
    if (cx > 0) { row_del_char(r, cx - 1); cx--; }
    else {
        cx = rows[cy - 1].len;
        row_append_string(&rows[cy - 1], r->chars, r->len);
        free(r->chars);
        memmove(&rows[cy], &rows[cy + 1], sizeof(erow) * (numrows - cy - 1));
        numrows--;
        cy--;
    }
    dirty = 1;
}

static void save(void) {
    if (!filename) { set_status("no filename — Ctrl-Q quits"); return; }
    int fd = open(filename, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { set_status("save failed: %s", filename); return; }
    int tot = 0;
    for (int i = 0; i < numrows; i++) {
        write(fd, rows[i].chars, rows[i].len);
        write(fd, "\n", 1);
        tot += rows[i].len + 1;
    }
    close(fd);
    dirty = 0;
    set_status("%d bytes written", tot);
}

static void move_cursor(int k) {
    erow *r = (cy >= numrows) ? NULL : &rows[cy];
    switch (k) {
        case ARROW_LEFT: if (cx > 0) cx--; else if (cy > 0) { cy--; cx = rows[cy].len; } break;
        case ARROW_RIGHT: if (r && cx < r->len) cx++; else if (r && cx == r->len) { cy++; cx = 0; } break;
        case ARROW_UP: if (cy > 0) cy--; break;
        case ARROW_DOWN: if (cy < numrows) cy++; break;
    }
    r = (cy >= numrows) ? NULL : &rows[cy];
    int rl = r ? r->len : 0;
    if (cx > rl) cx = rl;
}

static void process_key(void) {
    int c = read_key();
    switch (c) {
        case '\r': insert_nl(); break;
        case CTRL('q'): write(1, "\x1b[2J\x1b[H", 7); exit(0); break;
        case CTRL('s'): save(); break;
        case HOME_KEY: cx = 0; break;
        case END_KEY: if (cy < numrows) cx = rows[cy].len; break;
        case 0x7f: case CTRL('h'): case DEL_KEY: del_char(); break;
        case PAGE_UP: case PAGE_DOWN: {
            cy = (c == PAGE_UP) ? rowoff : rowoff + screenrows - 1;
            if (cy > numrows) cy = numrows;
            for (int i = 0; i < screenrows; i++) move_cursor(c == PAGE_UP ? ARROW_UP : ARROW_DOWN);
        } break;
        case ARROW_UP: case ARROW_DOWN: case ARROW_LEFT: case ARROW_RIGHT: move_cursor(c); break;
        case CTRL('p'): move_cursor(ARROW_UP); break;
        case CTRL('n'): move_cursor(ARROW_DOWN); break;
        case CTRL('b'): move_cursor(ARROW_LEFT); break;
        case CTRL('f'): move_cursor(ARROW_RIGHT); break;
        case CTRL('l'): case '\x1b': break;
        default: if (c >= 32 && c < 127) { if (cy == numrows) append_row("", 0); row_insert_char(&rows[cy], cx, c); cx++; } break;
    }
}

int main(int argc, char **argv) {
    const char *ce = getenv("COLUMNS"), *le = getenv("LINES");
    if (ce) { int v = atoi(ce); if (v >= 20 && v <= 200) screencols = v; }
    if (le) { int v = atoi(le); if (v >= 8 && v <= 60) screenrows = v - 2; }
    enable_raw();
    if (argc >= 2) {
        filename = strdup(argv[1]);
        FILE *f = fopen(filename, "r");
        if (f) {
            char *line = NULL; int cap = 0; int n;
            while ((n = getline(&line, &cap, f)) != -1) {
                while (n > 0 && (line[n-1] == '\n' || line[n-1] == '\r')) n--;
                append_row(line, n);
            }
            free(line);
            fclose(f);
            dirty = 0;
        }
    }
    set_status("Ctrl-Q quit | Ctrl-S save | arrows/Ctrl-BFPN move");
    while (1) { refresh(); process_key(); }
    return 0;
}
