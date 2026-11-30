// comm — compare two sorted files line by line (3 columns)
#include "stdio.h"
#include "string.h"
int main(int argc, char** argv, char** envp) {
    (void)envp;
    int sup[3] = {0, 0, 0};
    int a = 1;
    while (a < argc && argv[a][0] == '-' && argv[a][1] >= '1' && argv[a][1] <= '3' && !argv[a][2]) {
        sup[argv[a][1] - '1'] = 1; a++;
    }
    if (argc - a < 2) { fputs("usage: comm [-123] file1 file2\n", stderr); return 1; }
    FILE* fa = fopen(argv[a], "r");
    FILE* fb = fopen(argv[a + 1], "r");
    if (!fa || !fb) { fprintf(stderr, "comm: cannot open\n"); return 1; }
    char la[1024], lb[1024];
    int ea = !!fgets(la, sizeof(la), fa);
    int eb = !!fgets(lb, sizeof(lb), fb);
    const char* tabs[3] = {"", "\t", "\t\t"};
    while (ea || eb) {
        int c = ea && eb ? strcmp(la, lb) : ea ? -1 : 1;
        if (c <= 0) { if (!sup[0]) printf("%s%s", tabs[0], la); ea = !!fgets(la, sizeof(la), fa); }
        if (c >= 0) { if (!sup[1]) printf("%s%s", tabs[1], lb); eb = !!fgets(lb, sizeof(lb), fb); }
        if (c == 0 && sup[2]) { /* suppressed common */ }
        else if (c == 0 && !sup[2]) printf("%s%s", tabs[2], la);
        if (c == 0 && !sup[0] && sup[2]) { /* col1 already printed above — overlap handled by c<=0 */ }
    }
    fclose(fa); fclose(fb);
    return 0;
}
