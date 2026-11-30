// xargs — build argv from stdin lines and exec: xargs [-n max] prog [args...]
#include "stdio.h"
#include "string.h"
#include "stdlib.h"
#include "unistd.h"
int main(int argc, char** argv, char** envp) {
    (void)envp;
    int per = 0, a = 1;
    if (a < argc && !strcmp(argv[a], "-n") && a + 1 < argc) { per = atoi(argv[a + 1]); a += 2; }
    if (a >= argc) { fputs("usage: xargs [-n n] prog [args...]\n", stderr); return 1; }
    const char* prog = argv[a];
    char* av[40];
    int nav = 0;
    for (; a < argc && nav < 38; a++) av[nav++] = argv[a];
    char line[256];
    int ran = 0, status = 0;
    int batch = 0;
    while (fgets(line, sizeof(line), stdin)) {
        int n = strlen(line);
        while (n && (line[n-1] == '\n' || line[n-1] == '\r' || line[n-1] == ' ')) line[--n] = 0;
        if (!n) continue;
        av[nav] = line;
        av[nav + 1] = 0;
        // build argline from the fixed args + this input line
        char argline[512]; argline[0] = 0;
        for (int i = 1; i <= nav; i++) {          // av[0] is first fixed arg
            if (argline[0]) strcat(argline, " ");
            strcat(argline, av[i]);
        }
        int p = spawn(prog, argline[0] ? argline : 0);
        if (p >= 0) { int st = 0; waitpid(p, &st, 0); status = st; ran = 1; }
        else { fprintf(stderr, "xargs: %s: spawn failed\n", prog); return 1; }
        if (++batch >= (per ? per : 1 << 30)) batch = 0;
    }
    (void)ran;
    return status;
}
