// sort — line sort. Usage: sort [-rnu] [file]
//   -r reverse, -n numeric (leading int), -u unique
#include "stdio.h"
#include "stdlib.h"
#include "string.h"

static int rev, num;

static int cmp(const void* A, const void* B) {
    const char* a = *(char* const*)A, *b = *(char* const*)B;
    int r;
    if (num) {
        long x = atol(a), y = atol(b);
        r = x < y ? -1 : x > y ? 1 : 0;
    } else r = strcmp(a, b);
    return rev ? -r : r;
}

int main(int argc, char** argv) {
    int uniq = 0;
    const char* path = 0;
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (a[0] == '-' && a[1]) {
            for (int j = 1; a[j]; j++) {
                if (a[j] == 'r') rev = 1;
                else if (a[j] == 'n') num = 1;
                else if (a[j] == 'u') uniq = 1;
            }
        } else path = a;
    }
    FILE* f = stdin;
    if (path) {
        f = fopen(path, "rb");
        if (!f) { printf("sort: %s: no such file\n", path); return 2; }
    }
    int cap = 64, n = 0;
    char** lines = malloc(sizeof(char*) * cap);
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        int len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        if (n == cap) { cap *= 2; lines = realloc(lines, sizeof(char*) * cap); }
        lines[n] = malloc(len + 1);
        memcpy(lines[n], line, len + 1);
        n++;
    }
    qsort(lines, n, sizeof(char*), cmp);
    for (int i = 0; i < n; i++) {
        if (uniq && i && !strcmp(lines[i], lines[i - 1])) continue;
        printf("%s\n", lines[i]);
    }
    return 0;
}
