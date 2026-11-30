// P4 metadata test: mkdir/chdir/getcwd/stat/fstat/unlink through syscalls.
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "glibc_min.h"
#include "sys/stat.h"

int main(void) {
    char cwd[128];
    printf("cwd0: %s\n", getcwd(cwd, sizeof(cwd)) ? cwd : "?");

    int r = mkdir("SUBDIR", 0755);
    printf("mkdir SUBDIR -> %d\n", r);
    r = chdir("SUBDIR");
    printf("chdir SUBDIR -> %d\n", r);
    printf("cwd1: %s\n", getcwd(cwd, sizeof(cwd)) ? cwd : "?");

    int fd = open("IN.TXT", O_WRONLY | O_CREAT);
    write(fd, "abc", 3);
    struct stat st;
    int sr = fstat(fd, &st);
    printf("fstat -> %d size=%d dir=%d\n", sr, (int)st.st_size, S_ISDIR(st.st_mode));
    close(fd);

    sr = stat("IN.TXT", &st);
    printf("stat IN.TXT -> %d size=%d\n", sr, (int)st.st_size);
    r = unlink("IN.TXT");
    printf("unlink -> %d\n", r);
    sr = stat("IN.TXT", &st);
    printf("stat after unlink -> %d (ENOENT=%d)\n", sr, sr == -2);

    r = chdir("..");
    printf("chdir .. -> %d, cwd: %s\n", r, getcwd(cwd, sizeof(cwd)) ? cwd : "?");
    printf("DONE\n");
    return 0;
}
