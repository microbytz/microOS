// ls — real directory listing via opendir/readdir/stat.
// Usage: ls [-l] [path ...]
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "glibc_min.h"
#include "sys/stat.h"
#include "errno.h"

static int name_cmp(const void* a, const void* b) {
    return strcmp(*(const char**)a, *(const char**)b);
}

static void insert_sorted(char* names[], int* n, const char* name) {
    if (*n >= 32) return;
    names[*n] = strdup(name);
    (*n)++;
}

static int list_dir(const char* path, int long_fmt) {
    DIR* d = opendir(path);
    if (!d) { fprintf(stderr, "ls: %s: %s\n", path, strerror(errno)); return 1; }
    char* names[32];
    int n = 0;
    struct dirent* e;
    while ((e = readdir(d)) != 0) insert_sorted(names, &n, e->d_name);
    closedir(d);
    // selection sort on name (uint8-order strcmp, FS stores uppercase)
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++)
            if (name_cmp(&names[i], &names[j]) > 0) {
                char* t = names[i]; names[i] = names[j]; names[j] = t;
            }
    for (int i = 0; i < n; i++) {
        if (long_fmt) {
            char full[128];
            snprintf(full, sizeof(full), "%s/%s", path, names[i]);
            struct stat st;
            if (stat(full, &st) == 0)
                printf("  %s %6u %s\n",
                       S_ISDIR(st.st_mode) ? "d" : "-",
                       st.st_size, names[i]);
            else
                printf("  ? %6s %s\n", "-", names[i]);
        } else {
            printf("  %s\n", names[i]);
        }
        free(names[i]);
    }
    return 0;
}

int main(int argc, char** argv) {
    int long_fmt = 0, ret = 0, seen = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-l") == 0) { long_fmt = 1; continue; }
        seen = 1;
        struct stat st;
        if (stat(argv[i], &st) == 0 && S_ISDIR(st.st_mode)) {
            printf("%s:\n", argv[i]);
            ret |= list_dir(argv[i], long_fmt);
        } else if (stat(argv[i], &st) == 0) {
            printf("%s\n", argv[i]);
        } else {
            fprintf(stderr, "ls: %s: %s\n", argv[i], strerror(errno));
            ret = 1;
        }
    }
    if (!seen) ret = list_dir(".", long_fmt);
    printf("DONE\n");
    return ret;
}
