// head — first N lines. Usage: head [-n N|-N] [file]
#include "stdio.h"
#include "stdlib.h"
#include "string.h"

int main(int argc, char** argv) {
    int n = 10;
    const char* path = 0;
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (!strcmp(a, "-n") && i + 1 < argc) n = atoi(argv[++i]);
        else if (a[0] == '-' && a[1] >= '0' && a[1] <= '9') n = atoi(a + 1);
        else path = a;
    }
    FILE* f = stdin;
    if (path) {
        f = fopen(path, "rb");
        if (!f) { printf("head: %s: no such file\n", path); return 2; }
    }
    char line[1024];
    while (n-- > 0 && fgets(line, sizeof(line), f)) fputs(line, stdout);
    return 0;
}
