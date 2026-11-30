// cut — cut columns: -d delim -f fields (comma list, N-M ranges)
#include "stdio.h"
#include "string.h"
#include "stdlib.h"
int main(int argc, char** argv, char** envp) {
    (void)envp;
    char delim = '\t';
    const char* fields = 0;
    int a = 1;
    for (; a < argc; a++) {
        if (!strcmp(argv[a], "-d") && a + 1 < argc) delim = argv[++a][0];
        else if (!strcmp(argv[a], "-f") && a + 1 < argc) fields = argv[++a];
        else if (argv[a][0] != '-') break;
    }
    if (!fields) { fputs("usage: cut -d delim -f list [file]\n", stderr); return 1; }
    FILE* f = a < argc ? fopen(argv[a], "r") : stdin;
    if (!f) { fprintf(stderr, "cut: cannot open\n"); return 1; }
    char buf[1024];
    while (fgets(buf, sizeof(buf), f)) {
        int n = strlen(buf); if (n && buf[n-1] == '\n') buf[--n] = 0;
        int col = 1, first = 1;
        for (char* p = buf; ; col++) {
            char* e = strchr(p, delim);
            if (e) *e = 0;
            // range check: fields like "1,3-5,7"
            int want = 0;
            for (const char* q = fields; *q && !want;) {
                int lo = atoi(q), hi = lo;
                while (*q >= '0' && *q <= '9') q++;
                if (*q == '-') { q++; hi = atoi(q); while (*q >= '0' && *q <= '9') q++; }
                if (col >= lo && col <= hi) want = 1;
                if (*q == ',') q++; else break;
            }
            if (want) { if (!first) putchar(delim); fputs(p, stdout); first = 0; }
            if (!e) break;
            p = e + 1;
        }
        putchar('\n');
    }
    if (f != stdin) fclose(f);
    return 0;
}
