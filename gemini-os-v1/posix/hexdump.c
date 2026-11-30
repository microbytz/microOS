// hexdump — canonical hex+ASCII dump. Usage: hexdump [file]
// Reads stdin when no file is given. BSD-style `hexdump -C` layout.
#include "stdio.h"

int main(int argc, char** argv) {
    FILE* f = stdin;
    if (argc > 1) {
        f = fopen(argv[1], "rb");
        if (!f) { printf("hexdump: %s: no such file\n", argv[1]); return 1; }
    }
    unsigned char buf[16];
    unsigned off = 0;
    int n;
    while ((n = fread(buf, 1, 16, f)) > 0) {
        printf("%08x  ", off);
        for (int i = 0; i < 16; i++) {
            if (i < n) printf("%02x ", buf[i]); else printf("   ");
            if (i == 7) putchar(' ');
        }
        printf(" |");
        for (int i = 0; i < n; i++)
            putchar(buf[i] >= 32 && buf[i] <= 126 ? buf[i] : '.');
        printf("|\n");
        off += (unsigned)n;
    }
    printf("%08x\n", off);
    return 0;
}
