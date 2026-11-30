// wc — line/word/byte counts. Usage: wc [-lwc] [file]
#include "stdio.h"
#include "string.h"

int main(int argc, char** argv) {
    int fl = 0, fw = 0, fc = 0;
    const char* path = 0;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1]) {
            for (int j = 1; argv[i][j]; j++) {
                if (argv[i][j] == 'l') fl = 1;
                else if (argv[i][j] == 'w') fw = 1;
                else if (argv[i][j] == 'c') fc = 1;
            }
        } else path = argv[i];
    }
    if (!fl && !fw && !fc) fl = fw = fc = 1;
    FILE* f = stdin;
    if (path) {
        f = fopen(path, "rb");
        if (!f) { printf("wc: %s: no such file\n", path); return 2; }
    }
    long lines = 0, words = 0, bytes = 0;
    int in_word = 0, c;
    while ((c = fgetc(f)) != -1) {
        bytes++;
        if (c == '\n') lines++;
        int sp = c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
        if (!sp && !in_word) { words++; in_word = 1; }
        else if (sp) in_word = 0;
    }
    if (fl) printf("%ld ", lines);
    if (fw) printf("%ld ", words);
    if (fc) printf("%ld ", bytes);
    if (path) printf("%s", path);
    printf("\n");
    return 0;
}
