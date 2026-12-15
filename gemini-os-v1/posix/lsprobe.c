// lsprobe.c v2 — pointer-value tracking: prints the raw pointer of each
// name before use so the log shows exactly when/where corruption lands.
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "glibc_min.h"
#include "sys/stat.h"
#include "errno.h"

int main(int argc, char** argv) {
    (void)argc; (void)argv;
    DIR* d = opendir("/APPDATA");
    printf("LP2: opendir %x\n", (unsigned)(void*)d);
    if (!d) return 1;
    struct dirent* e;
    char* names[8];
    int n = 0;
    while ((e = readdir(d)) != 0 && n < 8) {
        names[n] = strdup(e->d_name);
        printf("LP2: dup %d %x [%s]\n", n, (unsigned)(void*)names[n], names[n]);
        n++;
    }
    closedir(d);
    printf("LP2: scanned %d n1=%x\n", n, n > 1 ? (unsigned)(void*)names[1] : 0);

    for (int i = 0; i < n; i++) {
        printf("LP2: a%d ptr=%x\n", i, (unsigned)(void*)names[i]);
        char full[128];
        snprintf(full, sizeof(full), "%s/%s", "/APPDATA", names[i]);
        printf("LP2: b%d full [%s]\n", i, full);
        struct stat st2;
        int r2 = stat(full, &st2);
        printf("LP2: c%d rc=%d\n", i, r2);
        printf("LP2: d%d %s %6u rc%d\n", i, names[i], st2.st_size, r2);
        printf("LP2: e%d done\n", i);
    }
    printf("LP2: DONE\n");
    return 0;
}
