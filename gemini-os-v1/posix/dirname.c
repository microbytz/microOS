// dirname — strip last path component
#include "stdio.h"
#include "string.h"
#include "libgen.h"
int main(int argc, char** argv, char** envp) {
    (void)envp;
    if (argc < 2) { fputs("usage: dirname path\n", stderr); return 1; }
    char buf[256];
    strncpy(buf, argv[1], sizeof(buf) - 1); buf[sizeof(buf) - 1] = 0;
    puts(dirname(buf));
    return 0;
}
