// more — page a file. Enter for next page, q + Enter to quit.
// (canonical input: keys need Enter — the console line-buffers.)
#include "stdio.h"
#include "string.h"

#define PAGE 22

int main(int argc, char** argv) {
    const char* path = 0;
    for (int i = 1; i < argc; i++)
        if (argv[i][0] != '-') path = argv[i];
    FILE* f = stdin;
    if (path) {
        f = fopen(path, "rb");
        if (!f) { printf("more: %s: no such file\n", path); return 2; }
    }
    char line[1024], cmd[16];
    int row = 0;
    while (fgets(line, sizeof(line), f)) {
        fputs(line, stdout);
        if (++row == PAGE) {
            printf("--more-- ");
            if (!fgets(cmd, sizeof(cmd), stdin) || cmd[0] == 'q') {
                printf("\n");
                return 0;
            }
            printf("\r          \r");
            row = 0;
        }
    }
    return 0;
}
