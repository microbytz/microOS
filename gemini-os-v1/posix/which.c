// which — locate a program in /APPS
#include "stdio.h"
#include "string.h"
#include "sys/stat.h"
int main(int argc, char** argv, char** envp) {
    (void)envp;
    if (argc < 2) { fputs("usage: which name\n", stderr); return 1; }
    struct stat st;
    char cand[128];
    const char* n = argv[1];
    const char* tries[] = { "%s", "/APPS/%s", "/APPS/%s.ELF", "/APPS/%s.EXE", 0 };
    for (int i = 0; tries[i]; i++) {
        snprintf(cand, sizeof(cand), tries[i], n);
        if (stat(cand, &st) == 0) { puts(cand); return 0; }
        char up[64]; unsigned j = 0;
        for (; cand[j]; j++) up[j] = (cand[j] >= 'a' && cand[j] <= 'z') ? cand[j] - 32 : cand[j];
        up[j] = 0;
        if (stat(up, &st) == 0) { puts(up); return 0; }
    }
    fprintf(stderr, "%s not found\n", n);
    return 1;
}
