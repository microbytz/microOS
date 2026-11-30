// nl — number lines
#include "stdio.h"
#include "string.h"
int main(int argc, char** argv, char** envp) {
    (void)envp;
    FILE* f = argc > 1 ? fopen(argv[1], "r") : stdin;
    if (!f) { fprintf(stderr, "nl: cannot open\n"); return 1; }
    char buf[1024];
    int n = 0;
    while (fgets(buf, sizeof(buf), f)) printf("%6d\t%s", ++n, buf);
    if (f != stdin) fclose(f);
    return 0;
}
