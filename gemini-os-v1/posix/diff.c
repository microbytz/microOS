// diff — compare two files line by line (unified-ish output: <,>,| markers)
#include "stdio.h"
#include "string.h"
#include "stdlib.h"

#define MAXLINES 4096

int main(int argc, char** argv, char** envp) {
    (void)envp;
    int brief = 0, a = 1;
    if (a < argc && !strcmp(argv[a], "-q")) { brief = 1; a++; }
    if (argc - a < 2) { fputs("usage: diff [-q] file1 file2\n", stderr); return 1; }
    FILE* fa = fopen(argv[a], "r");
    FILE* fb = fopen(argv[a + 1], "r");
    if (!fa || !fb) { fprintf(stderr, "diff: cannot open file\n"); return 2; }
    static char* A[MAXLINES], *B[MAXLINES];
    int na = 0, nb = 0;
    char buf[1024];
    while (na < MAXLINES && fgets(buf, sizeof(buf), fa)) {
        int n = strlen(buf); if (n && buf[n-1] == '\n') buf[--n] = 0;
        A[na++] = strdup(buf);
    }
    while (nb < MAXLINES && fgets(buf, sizeof(buf), fb)) {
        int n = strlen(buf); if (n && buf[n-1] == '\n') buf[--n] = 0;
        B[nb++] = strdup(buf);
    }
    fclose(fa); fclose(fb);
    // naive LCS on line hashes — fine for file sizes this FS handles
    static int dp[2][MAXLINES];
    int* prev = dp[0]; int* cur = dp[1];
    memset(prev, 0, sizeof(dp[0]));
    for (int i = na - 1; i >= 0; i--) {
        memset(cur, 0, sizeof(dp[0]));
        for (int j = nb - 1; j >= 0; j--) {
            if (!strcmp(A[i], B[j])) cur[j] = prev[j + 1] + 1;
            else cur[j] = prev[j] > cur[j + 1] ? prev[j] : cur[j + 1];
        }
        int* t = prev; prev = cur; cur = t;
    }
    // walk the LCS — prev[] holds dp[0] now
    int same = 1, i = 0, j = 0;
    while (i < na || j < nb) {
        if (i < na && j < nb && !strcmp(A[i], B[j])) { i++; j++; continue; }
        if (j < nb && (i == na || (i < na && j + 1 <= nb && prev[j + 1] >= (i + 1 <= na ? prev[j] : 0) + 0))) { }
        // simpler walk: emit deletions/insertions greedily using dp
        if (i < na && j < nb) {
            if (prev[j] > prev[j + 1]) { if (!brief) printf("< %s\n", A[i]); same = 0; i++; }
            else { if (!brief) printf("> %s\n", B[j]); same = 0; j++; }
        } else if (i < na) { if (!brief) printf("< %s\n", A[i]); same = 0; i++; }
        else { if (!brief) printf("> %s\n", B[j]); same = 0; j++; }
    }
    if (brief && !same) printf("Files %s and %s differ\n", argv[a], argv[a + 1]);
    return same ? 0 : 1;
}
