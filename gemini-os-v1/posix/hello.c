// Real POSIX-style test: unmodified-looking C using printf/malloc/exit.
// Compiled into a real ELF32 binary and run as a ring-3 process.
#include "stdio.h"
#include "stdlib.h"
#include "string.h"

int main(int argc, char** argv) {
    printf("hello from ELF32! argc=%d argv0=%s pid=%d\n", argc, argv[0], getpid());
    char* p = malloc(64);
    strcpy(p, "malloc works");
    printf("%s -> %s\n", p, "ok");
    free(p);
    return 0;
}
