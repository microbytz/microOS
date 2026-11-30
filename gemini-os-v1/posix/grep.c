// grep — line search with a compact backtracking regex.
// Regex atoms: literal, '.', '*' (zero-or-more of previous atom),
// '^'/'$' anchors, '[abc]', '[^abc]', '[a-z]'.
// Usage: grep [-ivnc] [-e pattern] pattern [file]
#include "stdio.h"
#include "string.h"

static int ignore_case;

static int lc(int c) {
    return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

// Match one atom (char/class/dot) at *pp against ch.
static int atom_match(const char* atom, int atom_len, int ch) {
    if (atom[0] == '.') return 1;
    if (atom[0] == '[') {
        int neg = atom[1] == '^';
        int i = neg ? 2 : 1, hit = 0;
        int a = ignore_case ? lc(ch) : ch;
        while (i < atom_len && atom[i] != ']') {
            if (i + 2 < atom_len && atom[i + 1] == '-' && atom[i + 2] != ']') {
                int lo = ignore_case ? lc(atom[i]) : atom[i];
                int hi = ignore_case ? lc(atom[i + 2]) : atom[i + 2];
                if (a >= lo && a <= hi) hit = 1;
                i += 3;
            } else {
                int x = ignore_case ? lc(atom[i]) : atom[i];
                if (a == x) hit = 1;
                i++;
            }
        }
        return neg ? !hit : hit;
    }
    return (ignore_case ? lc(atom[0]) : atom[0]) == (ignore_case ? lc(ch) : ch);
}

static int atom_len(const char* p) {
    if (p[0] != '[') return 1;
    int i = p[1] == '^' ? 2 : 1;
    while (p[i] && p[i] != ']') i++;
    return p[i] == ']' ? i + 1 : 1;
}

// re points at pattern (atom[+star])*, s at string position.
static int re_match(const char* re, const char* s) {
    if (!*re) return 1;
    if (*re == '$' && !re[1]) return !*s;
    int al = atom_len(re);
    if (re[al] == '*') {
        // greedy: consume as many atom matches as possible, then backtrack
        int n = 0;
        while (s[n] && atom_match(re, al, (unsigned char)s[n])) n++;
        for (; n >= 0; n--)
            if (re_match(re + al + 1, s + n)) return 1;
        return 0;
    }
    if (!*s || !atom_match(re, al, (unsigned char)*s)) return 0;
    return re_match(re + al, s + 1);
}

static int match(const char* re, const char* line) {
    if (*re == '^') return re_match(re + 1, line);
    for (const char* s = line;; s++) {
        if (re_match(re, s)) return 1;
        if (!*s) return 0;
    }
}

int main(int argc, char** argv) {
    int invert = 0, number = 0, count_only = 0;
    const char* pat = 0, *path = 0;
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (a[0] == '-' && a[1]) {
            if (!strcmp(a, "-e")) { if (++i < argc) pat = argv[i]; continue; }
            for (int j = 1; a[j]; j++) {
                if (a[j] == 'i') ignore_case = 1;
                else if (a[j] == 'v') invert = 1;
                else if (a[j] == 'n') number = 1;
                else if (a[j] == 'c') count_only = 1;
            }
        } else if (!pat) pat = a;
        else if (!path) path = a;
    }
    if (!pat) { printf("usage: grep [-ivnc] pattern [file]\n"); return 2; }

    FILE* f = stdin;
    if (path) {
        f = fopen(path, "rb");
        if (!f) { printf("grep: %s: no such file\n", path); return 2; }
    }
    char line[1024];
    int ln = 0, hits = 0;
    while (fgets(line, sizeof(line), f)) {
        ln++;
        int len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = 0;
        if (match(pat, line) != invert) {
            hits++;
            if (!count_only) {
                if (number) printf("%d:", ln);
                printf("%s\n", line);
            }
        }
    }
    if (count_only) printf("%d\n", hits);
    return hits ? 0 : 1;
}
