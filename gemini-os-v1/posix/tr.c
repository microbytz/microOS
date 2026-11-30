// tr — translate/delete characters (sbase subset: tr [-d] set1 set2)
#include "stdio.h"
#include "string.h"

static void expand(const char* s, unsigned char* out, int* n) {
    *n = 0;
    for (int i = 0; s[i] && *n < 256; i++) {
        if (s[i] == '-' && i > 0 && s[i + 1]) {
            for (int c = s[i - 1] + 1; c <= (unsigned char)s[i + 1]; c++) out[(*n)++] = (unsigned char)c;
            i++;
        } else if (s[i] == '\\' && s[i + 1]) {
            i++;
            out[(*n)++] = (s[i] == 'n') ? '\n' : (s[i] == 't') ? '\t' : (unsigned char)s[i];
        } else out[(*n)++] = (unsigned char)s[i];
    }
}

int main(int argc, char** argv, char** envp) {
    (void)envp;
    int del = 0, a = 1;
    if (a < argc && !strcmp(argv[a], "-d")) { del = 1; a++; }
    if (argc - a < (del ? 1 : 2)) { fputs("usage: tr [-d] set1 [set2]\n", stderr); return 1; }
    unsigned char s1[256], s2[256], map[256];
    int n1, n2;
    expand(argv[a], s1, &n1);
    if (!del) expand(argv[a + 1], s2, &n2); else n2 = 0;
    for (int i = 0; i < 256; i++) map[i] = (unsigned char)i;
    for (int i = 0; i < n1; i++) map[s1[i]] = del ? 0 : s2[i < n2 ? i : n2 - 1];
    int c;
    while ((c = getchar()) != -1) {
        int in = 0;
        for (int i = 0; i < n1; i++) if (s1[i] == c) { in = 1; break; }
        if (del) { if (!in) putchar(c); }
        else putchar(map[c]);
    }
    return 0;
}
