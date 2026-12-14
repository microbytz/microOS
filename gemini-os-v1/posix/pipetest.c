// pipetest.c — isolate kernel pipe/fork/EOF semantics for the bash port.
// Serial markers PIPE-T:* — parent reads until EOF after child writes+exits.
#include <stdio.h>
#include <unistd.h>
#include <sys/wait.h>

int main(int argc, char** argv) {
    (void)argc; (void)argv;
    printf("PIPE-T: start\n");
    int fds[2];
    int pr = pipe(fds);
    printf("PIPE-T: pipe rc=%d rfd=%d wfd=%d\n", pr, fds[0], fds[1]);

    int pid = fork();
    printf("PIPE-T: fork rc=%d\n", pid);
    if (pid == 0) {
        close(fds[0]);
        const char* msg = "child-data";
        int w = write(fds[1], msg, 10);
        printf("PIPE-T: child wrote %d\n", w);
        close(fds[1]);
        printf("PIPE-T: child exiting\n");
        exit(42);
    }
    close(fds[1]);
    printf("PIPE-T: parent closed write, reading\n");
    char buf[64];
    int total = 0, reads = 0;
    for (;;) {
        int n = read(fds[0], buf, sizeof(buf) - 1);
        reads++;
        if (reads > 1000) { printf("PIPE-T: LOOP-ESCAPE reads>1000\n"); break; }
        if (n < 0) { printf("PIPE-T: read err %d\n", n); break; }
        if (n == 0) { printf("PIPE-T: EOF after %d reads\n", reads); break; }
        total += n;
        buf[n] = 0;
        printf("PIPE-T: read %d bytes [%s]\n", n, buf);
    }
    printf("PIPE-T: total %d\n", total);
    int status = 0;
    int w = waitpid(pid, &status, 0);
    printf("PIPE-T: waitpid %d status %d\n", w, status);
    printf("PIPE-T: done\n");
    return 0;
}
