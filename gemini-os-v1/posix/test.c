// test / [ — POSIX condition evaluation: test expr | [ expr ]
#include "stdio.h"
#include "string.h"
#include "stdlib.h"
#include "sys/stat.h"
#include "unistd.h"

static int eval(int argc, char** argv, int a) {
    if (a >= argc) return 1;
    if (!strcmp(argv[a], "!")) return !eval(argc, argv, a + 1);
    // unary: -e -f -d -s -z -n
    if (argv[a][0] == '-' && argv[a][1] && !argv[a][2] && a + 1 < argc) {
        char op = argv[a][1];
        const char* v = argv[a + 1];
        struct stat st;
        switch (op) {
            case 'e': return stat(v, &st) == 0 ? 0 : 1;
            case 'f': return (stat(v, &st) == 0 && (st.st_mode & 0170000) == 0100000) ? 0 : 1;
            case 'd': { DIR* d = opendir(v); if (d) { closedir(d); return 0; } return 1; }
            case 's': return (stat(v, &st) == 0 && st.st_size > 0) ? 0 : 1;
            case 'z': return v[0] == 0 ? 0 : 1;
            case 'n': return v[0] != 0 ? 0 : 1;
        }
        return 2;
    }
    if (a + 2 < argc) {
        const char* l = argv[a]; const char* op = argv[a + 1]; const char* r = argv[a + 2];
        if (!strcmp(op, "="))  return strcmp(l, r) == 0 ? 0 : 1;
        if (!strcmp(op, "!=")) return strcmp(l, r) != 0 ? 0 : 1;
        long lv = atol(l), rv = atol(r);
        if (!strcmp(op, "-eq")) return lv == rv ? 0 : 1;
        if (!strcmp(op, "-ne")) return lv != rv ? 0 : 1;
        if (!strcmp(op, "-lt")) return lv <  rv ? 0 : 1;
        if (!strcmp(op, "-le")) return lv <= rv ? 0 : 1;
        if (!strcmp(op, "-gt")) return lv >  rv ? 0 : 1;
        if (!strcmp(op, "-ge")) return lv >= rv ? 0 : 1;
        return 2;
    }
    return argv[a][0] ? 0 : 1;   // single arg: true if non-empty
}
int main(int argc, char** argv, char** envp) {
    (void)envp;
    int a = 1;
    // if invoked as '[': last arg must be ']'
    if (argv[0][strlen(argv[0]) - 1] == '[') argc--;
    return eval(argc, argv, a);
}
