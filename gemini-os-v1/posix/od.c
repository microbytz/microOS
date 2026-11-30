// od — octal/hex dump: od [-x] [file]
#include "stdio.h"
#include "string.h"
int main(int argc, char** argv, char** envp) {
    (void)envp;
    int hex = 0, a = 1;
    if (a < argc && !strcmp(argv[a], "-x")) { hex = 1; a++; }
    FILE* f = a < argc ? fopen(argv[a], "r") : stdin;
    if (!f) { fprintf(stderr, "od: cannot open\n"); return 1; }
    unsigned char buf[16];
    unsigned off = 0;
    for (;;) {
        int n = fread(buf, 1, 16, f);
        if (n <= 0) break;
        printf("%07o ", off);
        for (int i = 0; i < 16; i += 2) {
            if (i + 1 < n) {
                if (hex) printf(" %02x%02x", buf[i+1], buf[i]);
                else printf(" %06o", (buf[i+1] << 8) | buf[i]);
            }
        }
        printf("\n");
        off += n;
        if (n < 16) break;
    }
    printf("%07o\n", off);
    if (f != stdin) fclose(f);
    return 0;
}
