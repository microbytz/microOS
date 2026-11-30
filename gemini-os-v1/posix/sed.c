// sed — stream editor: s/pat/rep/[g] and y/a/b/, plus -e scripts, -n quiet.
// Uses the libc POSIX regex (regex.h) — the first real consumer of regcomp.
#include "stdio.h"
#include "string.h"
#include "stdlib.h"
#include "regex.h"

static int quiet;

// substitute once/all via regexec; supports & in replacement.
static int subst(char* line, regex_t* re, const char* rep, int global) {
    int nsub = re->nsub > 10 ? 10 : re->nsub;
    regmatch_t m[10];
    char* p = line;
    char out[2048];
    int changed = 0;
    int off = 0;
    out[0] = 0;
    while (regexec(re, p, nsub, m, off ? REG_NOTBOL : 0) == 0) {
        changed = 1;
        strncat(out, p, (unsigned)m[0].rm_so);
        for (const char* r = rep; *r; r++) {
            if (*r == '&') strncat(out, p + m[0].rm_so, (unsigned)(m[0].rm_eo - m[0].rm_so));
            else if (*r == '\\' && r[1] >= '1' && r[1] <= '9') {
                int g = r[1] - '0';
                if (g < nsub && m[g].rm_so >= 0)
                    strncat(out, p + m[g].rm_so, (unsigned)(m[g].rm_eo - m[g].rm_so));
                r++;
            } else if (*r == '\\' && r[1]) { char t[2] = {r[1], 0}; strcat(out, t); r++; }
            else { char t[2] = {*r, 0}; strcat(out, t); }
        }
        int adv = m[0].rm_eo > m[0].rm_so ? m[0].rm_eo : m[0].rm_so + 1;
        off += adv;
        p += adv;
        if (!global) break;
        if (off > 4000) break;
    }
    strcat(out, p);
    if (changed) strcpy(line, out);
    return changed;
}

static int sed_line(char* line, const char* script) {
    // script: s/a/b/[g] | y/a/b/ | d | p — minimal set, '|' separated cmds
    char sc[512];
    strncpy(sc, script, sizeof(sc) - 1); sc[sizeof(sc) - 1] = 0;
    for (char* cmd = strtok(sc, ";"); cmd; cmd = strtok(0, ";")) {
        while (*cmd == ' ') cmd++;
        if (*cmd == 'd') { line[0] = 0; return 1; }
        if (*cmd == 'p') { puts(line); continue; }
        if (*cmd == 's' && cmd[1]) {
            char d = cmd[1];
            char* a = cmd + 2;
            char* p2 = strchr(a, d);
            if (!p2) continue;
            *p2 = 0;
            char* p3 = strchr(p2 + 1, d);
            int global = 0;
            char* rep = p2 + 1;
            if (p3) { *p3 = 0; global = strchr(p3 + 1, 'g') != 0; }
            regex_t re;
            if (regcomp(&re, a, REG_EXTENDED) == 0) {
                subst(line, &re, rep, global);
                regfree(&re);
            }
            continue;
        }
        if (*cmd == 'y' && cmd[1]) {
            char d = cmd[1];
            char* a = cmd + 2;
            char* p2 = strchr(a, d);
            if (!p2) continue;
            *p2 = 0;
            char* b = p2 + 1;
            char* p3 = strchr(b, d);
            if (p3) *p3 = 0;
            for (char* c = line; *c; c++) {
                char* f = strchr(a, *c);
                if (f && b[f - a]) *c = b[f - a];
            }
            continue;
        }
    }
    return 0;
}

int main(int argc, char** argv, char** envp) {
    (void)envp;
    const char* script = 0;
    int a = 1;
    for (; a < argc; a++) {
        if (!strcmp(argv[a], "-n")) quiet = 1;
        else if (!strcmp(argv[a], "-e") && a + 1 < argc) script = argv[++a];
        else if (!script) script = argv[a];
        else break;
    }
    if (!script) { fputs("usage: sed [-n] [-e script] script [file]\n", stderr); return 1; }
    FILE* f = a < argc ? fopen(argv[a], "r") : stdin;
    if (!f) { fprintf(stderr, "sed: %s: cannot open\n", argv[a]); return 1; }
    char buf[1024];
    while (fgets(buf, sizeof(buf), f)) {
        int n = strlen(buf);
        if (n && buf[n - 1] == '\n') buf[--n] = 0;
        int deleted = sed_line(buf, script);
        if (!quiet && !deleted) puts(buf);
    }
    if (f != stdin) fclose(f);
    return 0;
}
