// strings — extract printable strings of length >= min from a binary
#include "stdio.h"
#include "string.h"
#include "stdlib.h"
int main(int argc, char** argv, char** envp) {
    (void)envp;
    int min = 4, a = 1;
    if (a < argc && !strcmp(argv[a], "-n") && a + 1 < argc) { min = atoi(argv[a + 1]); a += 2; }
    FILE* f = a < argc ? fopen(argv[a], "r") : stdin;
    if (!f) { fprintf(stderr, "strings: cannot open\n"); return 1; }
    char buf[4096];
    int n = 0;
    int c;
    while ((c = fgetc(f)) >= 0) {
        if (c >= 32 && c < 127) {
            if (n < (int)sizeof(buf) - 1) buf[n++] = (char)c;
        } else {
            if (n >= min) { buf[n] = 0; puts(buf); }
            n = 0;
        }
    }
    if (n >= min) { buf[n] = 0; puts(buf); }
    if (f != stdin) fclose(f);
    return 0;
}
