// uniq — collapse adjacent duplicate lines. Usage: uniq [-cdu] [file]
//   -c prefix counts, -d only duplicates, -u only unique
#include "stdio.h"
#include "string.h"

int main(int argc, char** argv) {
    int count = 0, dups = 0, uni = 0;
    const char* path = 0;
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (a[0] == '-' && a[1]) {
            for (int j = 1; a[j]; j++) {
                if (a[j] == 'c') count = 1;
                else if (a[j] == 'd') dups = 1;
                else if (a[j] == 'u') uni = 1;
            }
        } else path = a;
    }
    FILE* f = stdin;
    if (path) {
        f = fopen(path, "rb");
        if (!f) { printf("uniq: %s: no such file\n", path); return 2; }
    }
    char line[1024], prev[1024] = "";
    int run = 0;
    for (;;) {
        int got = fgets(line, sizeof(line), f) != 0;
        if (got) {
            int len = strlen(line);
            while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        }
        if (!got || strcmp(line, prev)) {
            if (run) {
                int show = dups ? run > 1 : uni ? run == 1 : 1;
                if (show) {
                    if (count) printf("%d ", run);
                    printf("%s\n", prev);
                }
            }
            if (!got) break;
            strcpy(prev, line);
            run = 0;
        }
        run++;
    }
    return 0;
}
