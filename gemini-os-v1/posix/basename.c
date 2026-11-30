// basename — strip directory prefix (POSIX basename(3) + suffix support)
#include "stdio.h"
#include "string.h"
#include "libgen.h"
int main(int argc, char** argv, char** envp) {
    (void)envp;
    if (argc < 2) { fputs("usage: basename name [suffix]\n", stderr); return 1; }
    char buf[256];
    strncpy(buf, argv[1], sizeof(buf) - 1); buf[sizeof(buf) - 1] = 0;
    char* b = basename(buf);
    if (argc > 2) {
        int bl = strlen(b), sl = strlen(argv[2]);
        if (bl > sl && !strcmp(b + bl - sl, argv[2])) b[bl - sl] = 0;
    }
    puts(b);
    return 0;
}
