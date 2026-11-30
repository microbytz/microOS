// rev — reverse characters on each input line
#include "stdio.h"
#include "string.h"
int main(int argc, char** argv, char** envp) {
    (void)envp;
    char buf[1024];
    FILE* f = argc > 1 ? fopen(argv[1], "r") : stdin;
    if (!f) { fprintf(stderr, "rev: %s: cannot open\n", argv[1]); return 1; }
    while (fgets(buf, sizeof(buf), f)) {
        int n = strlen(buf);
        while (n > 0 && (buf[n-1] == '\n' || buf[n-1] == '\r')) buf[--n] = 0;
        for (int i = n - 1; i >= 0; i--) putchar(buf[i]);
        putchar('\n');
    }
    if (f != stdin) fclose(f);
    return 0;
}
