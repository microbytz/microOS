// tail — last N lines. Usage: tail [-n N|-N] [file]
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
    if (n <= 0) return 0;
    FILE* f = stdin;
    if (path) {
        f = fopen(path, "rb");
        if (!f) { printf("tail: %s: no such file\n", path); return 2; }
    }
    // Ring buffer of the last n lines.
    char** ring = malloc(sizeof(char*) * n);
    for (int i = 0; i < n; i++) ring[i] = 0;
    int count = 0, idx = 0;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        int len = strlen(line) + 1;
        if (ring[idx]) free(ring[idx]);
        ring[idx] = malloc(len);
        memcpy(ring[idx], line, len);
        idx = (idx + 1) % n;
        count++;
    }
    int shown = count < n ? count : n;
    int start = count < n ? 0 : idx;
    for (int i = 0; i < shown; i++) {
        fputs(ring[(start + i) % n], stdout);
    }
    return 0;
}
