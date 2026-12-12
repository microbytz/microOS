// basic.c - Gemini BASIC: small line-numbered BASIC interpreter.
//   basic            -> interactive immediate mode
//   basic file.bas   -> load and run a program
//   basic -e 'code'  -> execute inline code
//
// Supported core: PRINT, INPUT, LET/implicit assignment, IF/THEN/ELSE,
// GOTO, GOSUB/RETURN, FOR/NEXT, REM, SLEEP, END/STOP, integer and string
// variables, and a small expression/function set.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include "gemkit.h"

#define MAX_LINES 256
#define MAX_LINE_LEN 240
#define MAX_VARS 128
#define MAX_STR 160
#define FOR_DEPTH 16
#define GOSUB_DEPTH 32

typedef struct {
    int num;
    char text[MAX_LINE_LEN];
} Line;

typedef struct {
    char name[24];
    int is_str;
    long num;
    char str[MAX_STR];
} Var;

typedef struct {
    int is_str;
    long num;
    char str[MAX_STR];
} Val;

typedef struct {
    const char* p;
} Parser;

typedef struct {
    int var;
    long end;
    long step;
    int return_pc;
} ForFrame;

static Line prog[MAX_LINES];
static int nprog;
static Var vars[MAX_VARS];
static int nvars;
static ForFrame for_stack[FOR_DEPTH];
static int for_sp;
static int gosub_stack[GOSUB_DEPTH];
static int gosub_sp;
static int ctl_end;
static int ctl_jump_line = -1;
static int ctl_jump_index = -1;
static int exec_pc;
static int err_flag;
static char err_msg[96];

static void seterr(const char* msg) {
    if (!err_flag) {
        strncpy(err_msg, msg, sizeof(err_msg) - 1);
        err_msg[sizeof(err_msg) - 1] = 0;
    }
    err_flag = 1;
}

static void skipws(Parser* ps) {
    while (*ps->p == ' ' || *ps->p == '\t') ps->p++;
}

static int ci_char(char a, char b) {
    return toupper((unsigned char)a) == toupper((unsigned char)b);
}

static int ci_prefix(const char* s, const char* word, unsigned n) {
    for (unsigned i = 0; i < n; i++) {
        if (!s[i] || !ci_char(s[i], word[i])) return 0;
    }
    return 1;
}

static int word_boundary(char c) {
    return !isalnum((unsigned char)c) && c != '_' && c != '$';
}

static int match_kw(Parser* ps, const char* word) {
    skipws(ps);
    unsigned n = strlen(word);
    if (!ci_prefix(ps->p, word, n)) return 0;
    if (!word_boundary(ps->p[n])) return 0;
    ps->p += n;
    return 1;
}

static int consume(Parser* ps, char c) {
    skipws(ps);
    if (*ps->p != c) return 0;
    ps->p++;
    return 1;
}

static Val vnum(long n) {
    Val v;
    v.is_str = 0;
    v.num = n;
    v.str[0] = 0;
    return v;
}

static Val vstr(const char* s) {
    Val v;
    v.is_str = 1;
    v.num = 0;
    strncpy(v.str, s ? s : "", MAX_STR - 1);
    v.str[MAX_STR - 1] = 0;
    return v;
}

static long val_num(Val v) {
    return v.is_str ? atol(v.str) : v.num;
}

static void val_string(Val v, char* out, unsigned cap) {
    if (v.is_str) {
        strncpy(out, v.str, cap - 1);
        out[cap - 1] = 0;
    } else {
        snprintf(out, cap, "%ld", v.num);
    }
}

static int val_truth(Val v) {
    return v.is_str ? v.str[0] != 0 : v.num != 0;
}

static int find_var_name(const char* name, int create) {
    for (int i = 0; i < nvars; i++) {
        if (!strcmp(vars[i].name, name)) return i;
    }
    if (!create || nvars >= MAX_VARS) {
        if (create) seterr("too many variables");
        return -1;
    }
    int i = nvars++;
    strncpy(vars[i].name, name, sizeof(vars[i].name) - 1);
    vars[i].name[sizeof(vars[i].name) - 1] = 0;
    vars[i].is_str = strchr(name, '$') != 0;
    vars[i].num = 0;
    vars[i].str[0] = 0;
    return i;
}

static int parse_var_name(Parser* ps, char* out, unsigned cap) {
    skipws(ps);
    if (!isalpha((unsigned char)*ps->p)) return 0;
    unsigned n = 0;
    while ((isalnum((unsigned char)*ps->p) || *ps->p == '_') && n + 2 < cap) {
        out[n++] = (char)toupper((unsigned char)*ps->p++);
    }
    if (*ps->p == '$' && n + 2 < cap) out[n++] = *ps->p++;
    out[n] = 0;
    return n > 0;
}

static void assign_var(const char* name, Val v) {
    int idx = find_var_name(name, 1);
    if (idx < 0) return;
    if (vars[idx].is_str) {
        val_string(v, vars[idx].str, sizeof(vars[idx].str));
    } else {
        vars[idx].num = val_num(v);
    }
}

static Val read_var(const char* name) {
    int idx = find_var_name(name, 1);
    if (idx < 0) return vnum(0);
    if (vars[idx].is_str) return vstr(vars[idx].str);
    return vnum(vars[idx].num);
}

// ---- Gemini OS native state: one graphics window per program ----
static gk_win_t g_win;
static int g_win_w, g_win_h;

static void gem_window_create(long w, long h, const char* title) {
    if (w < 32) w = 32;
    if (h < 32) h = 32;
    if (w > 640) w = 640;
    if (h > 480) h = 480;
    g_win = gk_win_create(120, 90, (int)w, (int)h,
                          (title && title[0]) ? title : "BASIC");
    if (!g_win) {
        seterr("cannot create window");
        return;
    }
    g_win_w = (int)w;
    g_win_h = (int)h;
}

// Non-blocking key read: drains pending window events, returns the ASCII
// code of the first keypress or 0. Mouse/resize events are discarded.
static long gem_inkey(void) {
    if (!g_win) return 0;
    gk_event_t ev;
    while (gk_poll_event(g_win, &ev) == 1) {
        if (ev.type == GK_EVT_KEY) return (long)(ev.d0 & 0xff);
    }
    return 0;
}

static Val parse_expr(Parser* ps);

static Val bad_value(void) {
    if (!err_flag) seterr("syntax error");
    return vnum(0);
}

static int parse_ident(Parser* ps, char* out, unsigned cap) {
    return parse_var_name(ps, out, cap);
}

static Val parse_primary(Parser* ps) {
    if (err_flag) return vnum(0);
    skipws(ps);

    if (isdigit((unsigned char)*ps->p)) {
        long n = 0;
        // 0x hex literals (colors, bit masks)
        if (ps->p[0] == '0' && (ps->p[1] == 'x' || ps->p[1] == 'X')) {
            ps->p += 2;
            int any = 0;
            for (;;) {
                char c = *ps->p;
                int d;
                if (c >= '0' && c <= '9') d = c - '0';
                else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
                else break;
                n = n * 16 + d;
                any = 1;
                ps->p++;
            }
            if (!any) seterr("bad hex literal");
            return vnum(n);
        }
        while (isdigit((unsigned char)*ps->p)) n = n * 10 + (*ps->p++ - '0');
        return vnum(n);
    }

    if (*ps->p == '"') {
        char buf[MAX_STR];
        unsigned n = 0;
        ps->p++;
        while (*ps->p && *ps->p != '"') {
            if (n + 1 < sizeof(buf)) buf[n++] = *ps->p;
            ps->p++;
        }
        if (*ps->p != '"') {
            seterr("unterminated string");
            return vnum(0);
        }
        ps->p++;
        buf[n] = 0;
        return vstr(buf);
    }

    if (consume(ps, '(')) {
        Val v = parse_expr(ps);
        if (!consume(ps, ')')) seterr("missing )");
        return v;
    }

    if (isalpha((unsigned char)*ps->p)) {
        char name[24];
        if (!parse_ident(ps, name, sizeof(name))) return bad_value();
        skipws(ps);
        if (*ps->p == '(') {
            ps->p++;
            Val a = parse_expr(ps);
            Val b = vnum(0);
            skipws(ps);
            if (*ps->p == ',') {
                ps->p++;
                b = parse_expr(ps);
            }
            if (!consume(ps, ')')) {
                seterr("missing ) in function");
                return vnum(0);
            }
            if (!strcmp(name, "ABS")) return vnum(labs(val_num(a)));
            if (!strcmp(name, "INT")) return vnum(val_num(a));
            if (!strcmp(name, "SGN")) {
                long n = val_num(a);
                return vnum(n > 0 ? 1 : n < 0 ? -1 : 0);
            }
            if (!strcmp(name, "LEN")) {
                char tmp[MAX_STR];
                val_string(a, tmp, sizeof(tmp));
                return vnum(strlen(tmp));
            }
            if (!strcmp(name, "VAL")) {
                char tmp[MAX_STR];
                val_string(a, tmp, sizeof(tmp));
                return vnum(atol(tmp));
            }
            if (!strcmp(name, "ASC")) {
                char tmp[MAX_STR];
                val_string(a, tmp, sizeof(tmp));
                return vnum((unsigned char)tmp[0]);
            }
            if (!strcmp(name, "RND")) {
                long n = val_num(a);
                if (n <= 0) n = 1;
                return vnum(rand() % n);
            }
            if (!strcmp(name, "STR$")) {
                char tmp[32];
                snprintf(tmp, sizeof(tmp), "%ld", val_num(a));
                return vstr(tmp);
            }
            if (!strcmp(name, "CHR$")) {
                char tmp[2];
                tmp[0] = (char)(val_num(a) & 0xff);
                tmp[1] = 0;
                return vstr(tmp);
            }
            if (!strcmp(name, "MID$")) {
                char tmp[MAX_STR];
                val_string(a, tmp, sizeof(tmp));
                long start = val_num(b);
                if (start < 1) start = 1;
                if (start > (long)strlen(tmp)) return vstr("");
                return vstr(tmp + start - 1);
            }
            seterr("unknown function");
            return vnum(0);
        }
        if (!strcmp(name, "RND")) return vnum(rand() & 0x7fff);
        if (!strcmp(name, "INKEY")) return vnum(gem_inkey());
        if (!strcmp(name, "INKEY$")) {
            long k = gem_inkey();
            char tmp[2];
            tmp[0] = k ? (char)(k & 0xff) : 0;
            tmp[1] = 0;
            return vstr(k ? tmp : "");
        }
        if (!strcmp(name, "TICKS")) return vnum((long)gk_ticks());
        return read_var(name);
    }

    return bad_value();
}

static Val parse_unary(Parser* ps) {
    skipws(ps);
    if (consume(ps, '-')) {
        Val v = parse_unary(ps);
        return vnum(-val_num(v));
    }
    if (consume(ps, '+')) return parse_unary(ps);
    if (match_kw(ps, "NOT")) return vnum(!val_truth(parse_unary(ps)));
    return parse_primary(ps);
}

static Val parse_mul(Parser* ps) {
    Val left = parse_unary(ps);
    for (;;) {
        skipws(ps);
        if (consume(ps, '*')) {
            Val r = parse_unary(ps);
            left = vnum(val_num(left) * val_num(r));
        } else if (consume(ps, '/')) {
            Val r = parse_unary(ps);
            long d = val_num(r);
            if (!d) {
                seterr("division by zero");
                return vnum(0);
            }
            left = vnum(val_num(left) / d);
        } else if (consume(ps, '%') || match_kw(ps, "MOD")) {
            Val r = parse_unary(ps);
            long d = val_num(r);
            if (!d) {
                seterr("division by zero");
                return vnum(0);
            }
            left = vnum(val_num(left) % d);
        } else {
            return left;
        }
        if (err_flag) return vnum(0);
    }
}

static Val parse_add(Parser* ps) {
    Val left = parse_mul(ps);
    for (;;) {
        skipws(ps);
        if (consume(ps, '+')) {
            Val r = parse_mul(ps);
            if (left.is_str || r.is_str) {
                char a[MAX_STR], b[MAX_STR], out[MAX_STR];
                val_string(left, a, sizeof(a));
                val_string(r, b, sizeof(b));
                strncpy(out, a, sizeof(out) - 1);
                out[sizeof(out) - 1] = 0;
                strncat(out, b, sizeof(out) - strlen(out) - 1);
                left = vstr(out);
            } else {
                left = vnum(left.num + r.num);
            }
        } else if (consume(ps, '-')) {
            Val r = parse_mul(ps);
            left = vnum(val_num(left) - val_num(r));
        } else {
            return left;
        }
        if (err_flag) return vnum(0);
    }
}

static Val parse_cmp(Parser* ps) {
    Val left = parse_add(ps);
    for (;;) {
        skipws(ps);
        int op = 0;
        if (!strncmp(ps->p, "<>", 2)) { op = 1; ps->p += 2; }
        else if (!strncmp(ps->p, "<=", 2)) { op = 2; ps->p += 2; }
        else if (!strncmp(ps->p, ">=", 2)) { op = 3; ps->p += 2; }
        else if (*ps->p == '<') { op = 4; ps->p++; }
        else if (*ps->p == '>') { op = 5; ps->p++; }
        else if (*ps->p == '=') { op = 6; ps->p++; }
        else return left;

        Val right = parse_add(ps);
        int cmp;
        if (left.is_str || right.is_str) {
            char a[MAX_STR], b[MAX_STR];
            val_string(left, a, sizeof(a));
            val_string(right, b, sizeof(b));
            cmp = strcmp(a, b);
        } else {
            long a = val_num(left), b = val_num(right);
            cmp = a < b ? -1 : a > b ? 1 : 0;
        }
        int truth = 0;
        if (op == 1) truth = cmp != 0;
        else if (op == 2) truth = cmp <= 0;
        else if (op == 3) truth = cmp >= 0;
        else if (op == 4) truth = cmp < 0;
        else if (op == 5) truth = cmp > 0;
        else truth = cmp == 0;
        left = vnum(truth);
        if (err_flag) return vnum(0);
    }
}

static Val parse_and(Parser* ps) {
    Val left = parse_cmp(ps);
    while (match_kw(ps, "AND")) {
        Val right = parse_cmp(ps);
        left = vnum(val_truth(left) && val_truth(right));
    }
    return left;
}

static Val parse_expr(Parser* ps) {
    Val left = parse_and(ps);
    while (match_kw(ps, "OR")) {
        Val right = parse_and(ps);
        left = vnum(val_truth(left) || val_truth(right));
    }
    return left;
}

static void print_val(Val v) {
    if (v.is_str) fputs(v.str, stdout);
    else printf("%ld", v.num);
}

static void exec_text(const char* text);

static void stmt_print(Parser* ps) {
    int newline = 1;
    for (;;) {
        skipws(ps);
        if (!*ps->p) break;
        Val v = parse_expr(ps);
        if (err_flag) return;
        print_val(v);
        skipws(ps);
        if (*ps->p == ';') {
            ps->p++;
            skipws(ps);
            newline = *ps->p != 0;
            if (!*ps->p) break;
            continue;
        }
        if (*ps->p == ',') {
            ps->p++;
            fputs("    ", stdout);
            skipws(ps);
            newline = *ps->p != 0;
            if (!*ps->p) break;
            continue;
        }
        break;
    }
    if (newline) putchar('\n');
}

static void stmt_input(Parser* ps) {
    skipws(ps);
    if (*ps->p == '"') {
        Val prompt = parse_primary(ps);
        print_val(prompt);
        consume(ps, ';');
    } else {
        fputs("? ", stdout);
    }
    char name[24];
    if (!parse_var_name(ps, name, sizeof(name))) {
        seterr("INPUT expects a variable");
        return;
    }
    fflush(stdout);
    char buf[160];
    if (!fgets(buf, sizeof(buf), stdin)) buf[0] = 0;
    unsigned n = strlen(buf);
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
    int idx = find_var_name(name, 1);
    if (idx < 0) return;
    if (vars[idx].is_str) {
        strncpy(vars[idx].str, buf, sizeof(vars[idx].str) - 1);
        vars[idx].str[sizeof(vars[idx].str) - 1] = 0;
    } else {
        vars[idx].num = atol(buf);
    }
}

static void stmt_for(Parser* ps) {
    char name[24];
    if (!parse_var_name(ps, name, sizeof(name)) || strchr(name, '$')) {
        seterr("FOR expects a numeric variable");
        return;
    }
    if (!consume(ps, '=')) {
        seterr("FOR missing =");
        return;
    }
    Val start = parse_expr(ps);
    if (!match_kw(ps, "TO")) {
        seterr("FOR missing TO");
        return;
    }
    Val endv = parse_expr(ps);
    long step = 1;
    if (match_kw(ps, "STEP")) step = val_num(parse_expr(ps));
    if (err_flag) return;
    if (!step) {
        seterr("FOR STEP cannot be zero");
        return;
    }
    if (for_sp >= FOR_DEPTH) {
        seterr("FOR nesting too deep");
        return;
    }
    int vi = find_var_name(name, 1);
    if (vi < 0) return;
    vars[vi].num = val_num(start);
    for_stack[for_sp].var = vi;
    for_stack[for_sp].end = val_num(endv);
    for_stack[for_sp].step = step;
    for_stack[for_sp].return_pc = exec_pc;
    for_sp++;
}

static void stmt_next(Parser* ps) {
    if (!for_sp) {
        seterr("NEXT without FOR");
        return;
    }
    ForFrame* fr = &for_stack[for_sp - 1];
    skipws(ps);
    if (isalpha((unsigned char)*ps->p)) {
        char name[24];
        parse_var_name(ps, name, sizeof(name));
        if (strcmp(name, vars[fr->var].name)) {
            seterr("NEXT variable mismatch");
            return;
        }
    }
    vars[fr->var].num += fr->step;
    long v = vars[fr->var].num;
    int again = fr->step > 0 ? v <= fr->end : v >= fr->end;
    if (again) ctl_jump_index = fr->return_pc + 1;
    else for_sp--;
}

static void strip_else_copy(char* dst, const char* src, const char* elsepos) {
    unsigned n = elsepos ? (unsigned)(elsepos - src) : strlen(src);
    if (n >= MAX_LINE_LEN) n = MAX_LINE_LEN - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

static const char* find_else(const char* s) {
    int quote = 0;
    for (; *s; s++) {
        if (*s == '"') quote = !quote;
        if (!quote && ci_prefix(s, "ELSE", 4) && word_boundary(s[4])) {
            int before_ok = (s == 0) || word_boundary(s[-1]) || s[-1] == ' ';
            if (before_ok) return s;
        }
    }
    return 0;
}

static void stmt_if(Parser* ps) {
    Val cond = parse_expr(ps);
    if (err_flag) return;
    if (!match_kw(ps, "THEN")) {
        seterr("IF missing THEN");
        return;
    }
    skipws(ps);
    const char* rest = ps->p;
    const char* ep = find_else(rest);
    if (!val_truth(cond)) {
        if (ep) exec_text(ep + 4);
        return;
    }
    skipws(ps);
    if (isdigit((unsigned char)*rest)) {
        char tmp[MAX_LINE_LEN];
        strip_else_copy(tmp, rest, ep);
        Parser q = { tmp };
        long target = val_num(parse_expr(&q));
        if (!err_flag) ctl_jump_line = (int)target;
        return;
    }
    char tmp[MAX_LINE_LEN];
    strip_else_copy(tmp, rest, ep);
    exec_text(tmp);
}

static int parse_line_target(Parser* ps, long* out) {
    Val v = parse_expr(ps);
    if (err_flag) return 0;
    *out = val_num(v);
    return 1;
}

// Parse comma-separated expressions into out[]; returns count, or -1 on error.
static int parse_args(Parser* ps, Val* out, int max) {
    int n = 0;
    for (;;) {
        if (n >= max) {
            seterr("too many arguments");
            return -1;
        }
        out[n++] = parse_expr(ps);
        if (err_flag) return -1;
        skipws(ps);
        if (*ps->p != ',') break;
        ps->p++;
    }
    return n;
}

static void stmt_window(Parser* ps) {
    Val a[3];
    int n = parse_args(ps, a, 3);
    if (n < 2) {
        if (!err_flag) seterr("WINDOW wants width, height [, title]");
        return;
    }
    char title[64] = "BASIC";
    if (n >= 3) val_string(a[2], title, sizeof(title));
    gem_window_create(val_num(a[0]), val_num(a[1]), title);
}

static int need_window(void) {
    if (!g_win) {
        seterr("no window - use WINDOW first");
        return 0;
    }
    return 1;
}

static void stmt_wclear(Parser* ps) {
    if (!need_window()) return;
    skipws(ps);
    long color = 0x00FFFFFF;
    if (*ps->p) color = val_num(parse_expr(ps));
    gk_fill_rect(g_win, 0, 0, g_win_w, g_win_h, (uint32_t)color);
}

static void stmt_pixel(Parser* ps) {
    if (!need_window()) return;
    Val a[3];
    if (parse_args(ps, a, 3) < 3) {
        if (!err_flag) seterr("PIXEL wants x, y, color");
        return;
    }
    gk_set_pixel(g_win, (int)val_num(a[0]), (int)val_num(a[1]), (uint32_t)val_num(a[2]));
}

static void stmt_rect(Parser* ps) {
    if (!need_window()) return;
    Val a[5];
    if (parse_args(ps, a, 5) < 5) {
        if (!err_flag) seterr("RECT wants x, y, w, h, color");
        return;
    }
    gk_fill_rect(g_win, (int)val_num(a[0]), (int)val_num(a[1]),
                 (int)val_num(a[2]), (int)val_num(a[3]), (uint32_t)val_num(a[4]));
}

static void stmt_text(Parser* ps) {
    if (!need_window()) return;
    Val a[4];
    if (parse_args(ps, a, 4) < 4) {
        if (!err_flag) seterr("TEXT wants x, y, string, color");
        return;
    }
    char buf[MAX_STR];
    val_string(a[2], buf, sizeof(buf));
    gk_draw_string(g_win, (int)val_num(a[0]), (int)val_num(a[1]), buf,
                   (uint32_t)val_num(a[3]));
}

// BEEP freq [, ms]  freq 0 silences; with ms the tone plays then stops.
static void stmt_beep(Parser* ps) {
    Val a[2];
    int n = parse_args(ps, a, 2);
    if (n < 1) {
        if (!err_flag) seterr("BEEP wants frequency [, ms]");
        return;
    }
    long freq = val_num(a[0]);
    long ms = (n >= 2) ? val_num(a[1]) : 0;
    if (freq <= 0) {
        gk_beep(0);
        return;
    }
    gk_beep((uint32_t)freq);
    if (ms > 0) {
        gk_sleep_ms((uint32_t)ms);
        gk_beep(0);
    }
}

static void exec_statement(const char* text) {
    if (err_flag || ctl_end) return;
    Parser ps = { text };
    skipws(&ps);
    if (!*ps.p) return;

    if (*ps.p == '\'' || match_kw(&ps, "REM")) return;
    if (match_kw(&ps, "PRINT") || consume(&ps, '?')) { stmt_print(&ps); return; }
    if (match_kw(&ps, "INPUT")) { stmt_input(&ps); return; }
    if (match_kw(&ps, "END") || match_kw(&ps, "STOP")) { ctl_end = 1; return; }
    if (match_kw(&ps, "EXIT") || match_kw(&ps, "QUIT")) { ctl_end = 1; return; }
    if (match_kw(&ps, "GOTO")) {
        long target;
        if (parse_line_target(&ps, &target)) ctl_jump_line = (int)target;
        return;
    }
    if (match_kw(&ps, "GOSUB")) {
        long target;
        if (!parse_line_target(&ps, &target)) return;
        if (gosub_sp >= GOSUB_DEPTH) {
            seterr("GOSUB nesting too deep");
            return;
        }
        gosub_stack[gosub_sp++] = exec_pc + 1;
        ctl_jump_line = (int)target;
        return;
    }
    if (match_kw(&ps, "RETURN")) {
        if (!gosub_sp) {
            seterr("RETURN without GOSUB");
            return;
        }
        ctl_jump_index = gosub_stack[--gosub_sp];
        return;
    }
    if (match_kw(&ps, "IF")) { stmt_if(&ps); return; }
    if (match_kw(&ps, "FOR")) { stmt_for(&ps); return; }
    if (match_kw(&ps, "NEXT")) { stmt_next(&ps); return; }
    if (match_kw(&ps, "SLEEP")) {
        long ms = val_num(parse_expr(&ps));
        if (ms > 0) {
#ifdef GEMKIT_HOST
            clock_t end = clock() + (clock_t)((ms * CLOCKS_PER_SEC + 999) / 1000);
            while (clock() < end) { }
#else
            gk_sleep_ms((uint32_t)ms);
#endif
        }
        return;
    }
    if (match_kw(&ps, "CLS")) {
        fputs("\f", stdout);
        return;
    }

    if (match_kw(&ps, "WINDOW")) { stmt_window(&ps); return; }
    if (match_kw(&ps, "WCLEAR")) { stmt_wclear(&ps); return; }
    if (match_kw(&ps, "PIXEL")) { stmt_pixel(&ps); return; }
    if (match_kw(&ps, "RECT")) { stmt_rect(&ps); return; }
    if (match_kw(&ps, "TEXT")) { stmt_text(&ps); return; }
    if (match_kw(&ps, "BEEP")) { stmt_beep(&ps); return; }

    int explicit_let = match_kw(&ps, "LET");
    Parser save = ps;
    char name[24];
    if (parse_var_name(&ps, name, sizeof(name))) {
        skipws(&ps);
        if (*ps.p == '=') {
            ps.p++;
            Val v = parse_expr(&ps);
            if (!err_flag) assign_var(name, v);
            return;
        }
    }
    if (explicit_let) {
        seterr("LET expects variable = expression");
        return;
    }
    ps = save;
    (void)ps;
    seterr("unknown statement");
}

static void exec_text(const char* text) {
    char part[MAX_LINE_LEN];
    unsigned n = 0;
    int quote = 0;
    const char* p = text;
    for (;;) {
        char c = *p;
        int at_end = c == 0;
        if (c == '"') quote = !quote;
        if (at_end || (c == ':' && !quote)) {
            part[n] = 0;
            exec_statement(part);
            n = 0;
            if (at_end || err_flag || ctl_end || ctl_jump_line >= 0 || ctl_jump_index >= 0) break;
        } else if (n + 1 < sizeof(part)) {
            part[n++] = c;
        }
        if (at_end) break;
        p++;
    }
}

static int find_line(int num) {
    for (int i = 0; i < nprog; i++) {
        if (prog[i].num == num) return i;
    }
    return -1;
}

static void reset_runtime(void) {
    g_win = 0;
    g_win_w = g_win_h = 0;
    nvars = 0;
    for_sp = 0;
    gosub_sp = 0;
    ctl_end = 0;
    ctl_jump_line = -1;
    ctl_jump_index = -1;
    err_flag = 0;
    err_msg[0] = 0;
}

static void report_error(int line) {
    if (!err_flag) return;
    printf("?%s", err_msg);
    if (line > 0) printf(" IN %d", line);
    putchar('\n');
    err_flag = 0;
    err_msg[0] = 0;
}

static int run_program(void) {
    reset_runtime();
    srand(1);
    int pc = 0;
    while (pc >= 0 && pc < nprog && !ctl_end) {
        exec_pc = pc;
        int line = prog[pc].num;
        pc++;
        exec_text(prog[exec_pc].text);
        if (err_flag) {
            report_error(line);
            return 1;
        }
        if (ctl_jump_line >= 0) {
            int idx = find_line(ctl_jump_line);
            if (idx < 0) {
                printf("?undefined line %d IN %d\n", ctl_jump_line, line);
                ctl_jump_line = -1;
                return 1;
            }
            pc = idx;
            ctl_jump_line = -1;
        } else if (ctl_jump_index >= 0) {
            pc = ctl_jump_index;
            ctl_jump_index = -1;
        }
    }
    return 0;
}

static void trim_line(char* s) {
    unsigned n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
}

static int store_line(const char* input) {
    Parser ps = { input };
    skipws(&ps);
    if (!isdigit((unsigned char)*ps.p)) return 0;
    int num = 0;
    while (isdigit((unsigned char)*ps.p)) num = num * 10 + (*ps.p++ - '0');
    skipws(&ps);
    int idx = find_line(num);
    if (!*ps.p) {
        if (idx >= 0) {
            memmove(&prog[idx], &prog[idx + 1], (nprog - idx - 1) * sizeof(prog[0]));
            nprog--;
        }
        return 1;
    }
    if (idx < 0) {
        if (nprog >= MAX_LINES) {
            printf("?program too large\n");
            return 1;
        }
        idx = nprog++;
        prog[idx].num = num;
    }
    strncpy(prog[idx].text, ps.p, sizeof(prog[idx].text) - 1);
    prog[idx].text[sizeof(prog[idx].text) - 1] = 0;
    while (idx > 0 && prog[idx - 1].num > prog[idx].num) {
        Line tmp = prog[idx - 1];
        prog[idx - 1] = prog[idx];
        prog[idx] = tmp;
        idx--;
    }
    return 1;
}

static int load_program(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) return 0;
    nprog = 0;
    char buf[MAX_LINE_LEN];
    int auto_line = 10;
    while (fgets(buf, sizeof(buf), f)) {
        trim_line(buf);
        if (!buf[0]) continue;
        char* p = buf;
        while (*p == ' ' || *p == '\t') p++;
        if (!isdigit((unsigned char)*p)) {
            char numbered[MAX_LINE_LEN + 16];
            snprintf(numbered, sizeof(numbered), "%d %s", auto_line, p);
            auto_line += 10;
            store_line(numbered);
        } else {
            store_line(p);
        }
    }
    fclose(f);
    return 1;
}

static void list_program(void) {
    for (int i = 0; i < nprog; i++) printf("%d %s\n", prog[i].num, prog[i].text);
}

static int starts_word(const char* s, const char* w) {
    unsigned n = strlen(w);
    return ci_prefix(s, w, n) && word_boundary(s[n]);
}

static void repl(void) {
    char line[MAX_LINE_LEN];
    fputs("Gemini BASIC ready. Type RUN, LIST, NEW, or EXIT.\n", stdout);
    for (;;) {
        fputs("basic> ", stdout);
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) break;
        trim_line(line);
        if (!line[0]) continue;
        if (starts_word(line, "EXIT") || starts_word(line, "QUIT")) break;
        if (starts_word(line, "NEW")) { nprog = 0; continue; }
        if (starts_word(line, "LIST")) { list_program(); continue; }
        if (starts_word(line, "RUN")) { run_program(); continue; }
        if (store_line(line)) continue;
        ctl_end = 0;
        ctl_jump_line = ctl_jump_index = -1;
        exec_pc = 0;
        exec_text(line);
        report_error(0);
        ctl_end = 0;
    }
}

static void usage(void) {
    fputs("usage: basic [file.bas] | basic -e code...\n", stdout);
}

int main(int argc, char** argv) {
    if (argc >= 2 && !strcmp(argv[1], "-e")) {
        char code[2048];
        code[0] = 0;
        for (int i = 2; i < argc; i++) {
            if (i > 2) strncat(code, " ", sizeof(code) - strlen(code) - 2);
            strncat(code, argv[i], sizeof(code) - strlen(code) - 2);
        }
        exec_text(code);
        if (err_flag) {
            report_error(0);
            return 1;
        }
        return 0;
    }
    if (argc >= 2) {
        if (!load_program(argv[1])) {
            printf("basic: cannot open %s\n", argv[1]);
            usage();
            return 1;
        }
        return run_program();
    }
    repl();
    return 0;
}
