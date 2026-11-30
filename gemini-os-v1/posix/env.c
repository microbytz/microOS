// env — print environment or run with modified env
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
extern char** environ;
int main(int argc, char** argv, char** envp) {
    (void)envp;
    if (argc == 1) {
        for (char** e = environ; e && *e; e++) puts(*e);
        return 0;
    }
    // env VAR=val ... — set then exec remaining args (simple subset)
    int i = 1;
    for (; i < argc && strchr(argv[i], '='); i++) {
        char kv[128];
        strncpy(kv, argv[i], sizeof(kv) - 1); kv[sizeof(kv) - 1] = 0;
        char* eq = strchr(kv, '=');
        *eq = 0;
        setenv(kv, eq + 1, 1);
    }
    if (i >= argc) {
        for (char** e = environ; e && *e; e++) puts(*e);
        return 0;
    }
    return execvp(argv[i], &argv[i]);
}
