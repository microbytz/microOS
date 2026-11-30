// Pipes + dup2 redirect test.
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "glibc_min.h"

int main(void) {
    // 1) anonymous pipe loopback
    int fds[2];
    int r = pipe(fds);
    printf("pipe -> %d (r=%d w=%d)\n", r, fds[0], fds[1]);
    write(fds[1], "through the pipe\n", 17);
    char buf[32];
    int n = read(fds[0], buf, sizeof(buf) - 1);
    buf[n < 0 ? 0 : n] = 0;
    printf("pipe read %d: '%s'\n", n, buf);
    close(fds[0]); close(fds[1]);

    // 2) dup2 stdout redirect to a file
    int saved = dup(1);                       // save real stdout
    int f = open("OUT.TXT", O_WRONLY | O_CREAT | O_TRUNC);
    printf("open OUT.TXT -> fd=%d saved=%d\n", f, saved);
    dup2(f, 1);                               // fd 1 now points at the file
    printf("this line lands in OUT.TXT\n");   // invisible on serial
    dup2(saved, 1);                           // restore console stdout
    close(saved); close(f);
    printf("redirected stdout back\n");

    // verify the file got it
    f = open("OUT.TXT", O_RDONLY);
    n = read(f, buf, sizeof(buf) - 1);
    buf[n < 0 ? 0 : n] = 0;
    printf("OUT.TXT says: '%s'\n", buf);
    close(f);
    printf("DONE\n");
    return 0;
}
