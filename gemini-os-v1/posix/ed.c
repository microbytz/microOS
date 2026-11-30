// ed — the classic Unix line editor (miniature).
// Commands:
//   <n>        set current line        p         print current line
//   <n>,<m>p   print range             n         print numbered
//   d          delete current          a         append after current (end with '.')
//   i          insert before current   s/x/y/    substitute on current line
//   w          write file              q         quit
//   . = current line, $ = last line
#include "stdio.h"
#include "stdlib.h"
#include "string.h"

#define MAXLINES 4096
#define MAXLEN   512

static char* lines[MAXLINES];
static int nlines, cur;
static char fname[128];
static int dirty;

static int addr(const char** pp, int def) {
    const char* p = *pp;
    if (*p == '.') { *pp = p + 1; return cur; }
    if (*p == '$') { *pp = p + 1; return nlines; }
    int v = 0, got = 0;
    while (*p >= '0' && *p <= '9') { v = v * 10 + *p++ - '0'; got = 1; }
    *pp = p;
    return got ? v : def;
}

static void put_line(int i, const char* s) {
    int l = strlen(s);
    while (l && (s[l - 1] == '\n' || s[l - 1] == '\r')) l--;
    char* nl = malloc(l + 1);
    memcpy(nl, s, l); nl[l] = 0;
    if (lines[i]) free(lines[i]);
    lines[i] = nl;
}

static void insert_at(int i, const char* s) {
    if (nlines >= MAXLINES) { printf("? buffer full\n"); return; }
    if (i < 0) i = 0;
    if (i > nlines) i = nlines;
    memmove(lines + i + 1, lines + i, (nlines - i) * sizeof(char*));
    lines[i] = 0;
    put_line(i, s);
    nlines++;
    cur = i;
    dirty = 1;
}

static void input_mode(int pos) {
    char buf[MAXLEN];
    while (fgets(buf, sizeof(buf), stdin)) {
        int l = strlen(buf);
        while (l && (buf[l - 1] == '\n' || buf[l - 1] == '\r')) buf[--l] = 0;
        if (buf[0] == '.' && !buf[1]) return;
        insert_at(pos++, buf);
    }
}

int main(int argc, char** argv) {
    if (argc > 1) {
        strncpy(fname, argv[1], sizeof(fname) - 1);
        FILE* f = fopen(fname, "rb");
        if (f) {
            char buf[MAXLEN];
            while (fgets(buf, sizeof(buf), f) && nlines < MAXLINES) {
                lines[nlines] = 0;
                put_line(nlines, buf);
                nlines++;
            }
            fclose(f);
            printf("%d lines\n", nlines);
        }
        cur = nlines;
    }
    char cmd[MAXLEN];
    for (;;) {
        printf(": ");
        if (!fgets(cmd, sizeof(cmd), stdin)) break;
        int l = strlen(cmd);
        while (l && (cmd[l - 1] == '\n' || cmd[l - 1] == '\r')) cmd[--l] = 0;
        const char* p = cmd;
        while (*p == ' ') p++;
        if (!*p) continue;

        int a1 = addr(&p, cur), a2 = a1;
        if (*p == ',') { p++; a2 = addr(&p, nlines); }
        if (a1 < 1) a1 = 1;
        if (a2 > nlines) a2 = nlines;
        cur = a2 ? a2 : a1;

        switch (*p) {
        case 'q': return 0;
        case 'p':
            for (int i = a1; i <= a2; i++) if (lines[i - 1]) printf("%s\n", lines[i - 1]);
            break;
        case 'n':
            for (int i = a1; i <= a2; i++) if (lines[i - 1]) printf("%d\t%s\n", i, lines[i - 1]);
            break;
        case 'd':
            for (int i = a2; i >= a1; i--) {
                free(lines[i - 1]);
                memmove(lines + i - 1, lines + i, (nlines - i) * sizeof(char*));
                nlines--;
            }
            cur = a1 > nlines ? nlines : a1;
            dirty = 1;
            break;
        case 'a': input_mode(a2); break;
        case 'i': input_mode(a2 ? a2 - 1 : 0); break;
        case 's': {
            // s/old/new/ on current line
            p++;
            char d = *p++;
            const char* o = p;
            while (*p && *p != d) p++;
            char old[128]; int ol = (int)(p - o);
            if (ol >= (int)sizeof(old)) ol = sizeof(old) - 1;
            memcpy(old, o, ol); old[ol] = 0;
            if (*p) p++;
            const char* nw = p;
            while (*p && *p != d) p++;
            char newb[128]; int nl_ = (int)(p - nw);
            if (nl_ >= (int)sizeof(newb)) nl_ = sizeof(newb) - 1;
            memcpy(newb, nw, nl_); newb[nl_] = 0;
            char* cl = cur && lines[cur - 1] ? lines[cur - 1] : 0;
            char* hit = cl ? strstr(cl, old) : 0;
            if (!hit || !ol) { printf("?\n"); break; }
            char nb[MAXLEN];
            int pre = (int)(hit - cl);
            if (pre + nl_ + (int)strlen(hit + ol) >= MAXLEN) { printf("?\n"); break; }
            memcpy(nb, cl, pre);
            memcpy(nb + pre, newb, nl_);
            strcpy(nb + pre + nl_, hit + ol);
            put_line(cur - 1, nb);
            dirty = 1;
            printf("%s\n", lines[cur - 1]);
            break;
        }
        case 'w': {
            const char* target = fname[0] ? fname : "OUT.TXT";
            FILE* f = fopen(target, "wb");
            if (!f) { printf("? cannot write %s\n", target); break; }
            int bytes = 0;
            for (int i = 0; i < nlines; i++)
                bytes += fprintf(f, "%s\n", lines[i]);
            fclose(f);
            dirty = 0;
            printf("%d bytes\n", bytes);
            break;
        }
        case '=':
            printf("%d\n", cur);
            break;
        default:
            printf("?\n");
            break;
        }
    }
    return 0;
}
