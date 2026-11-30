// yes — print a string repeatedly (sbase-compatible)
#include "stdio.h"
#include "string.h"
int main(int argc, char** argv, char** envp) {
    (void)envp;
    const char* s = (argc > 1) ? argv[1] : "y";
    int n = 0;
    char buf[1024];
    for (int i = 1; i < argc; i++) {
        n += snprintf(buf + n, sizeof(buf) - n, "%s%s", i > 1 ? " " : "", argv[i]);
    }
    if (argc > 1) strcat(buf, "\n"); else strcpy(buf, "y\n");
    for (;;) { write(1, buf, strlen(buf)); if (++n < 0) break; }
    return 0;
}
