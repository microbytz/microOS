// shltest.c — interactive-mode bash driver: fork, child execve's bash -i
// with stdin on a pipe, parent feeds commands and reaps. Serial markers
// SHL-T:* — bash's own stdout goes to serial so prompts/echo are visible.
#include <stdio.h>
#include <unistd.h>
#include <sys/wait.h>

int main(int argc, char** argv) {
    (void)argc; (void)argv;
    printf("SHL-T: start\n");
    int fds[2];
    if (pipe(fds) < 0) { printf("SHL-T: pipe fail\n"); return 1; }

    int pid = fork();
    if (pid == 0) {
        close(fds[1]);
        dup2(fds[0], 0);
        close(fds[0]);
        char* bargv[3];
        bargv[0] = "bash";
        bargv[1] = "-i";
        bargv[2] = 0;
        execve("/APPS/BASH.ELF", bargv, 0);
        printf("SHL-T: execve FAILED\n");
        exit(127);
    }
    close(fds[0]);
    printf("SHL-T: spawned pid=%d\n", pid);
    const char* script =
        "echo int-echo-ok\n"
        "X=$((6*7))\n"
        "echo int-arith $X\n"
        "cat /APPS/TEST.SH > /dev/null\n"
        "echo int-ext-rc $?\n"
        "exit\n";
    int total = 0;
    const char* p = script;
    while (*p) {
        int n = 0;
        while (p[n]) n++;
        int w = write(fds[1], p, n);
        if (w < 0) { printf("SHL-T: write err\n"); break; }
        total += w;
        p += w;
    }
    close(fds[1]);
    printf("SHL-T: fed %d bytes, waiting\n", total);
    int status = 0;
    int wpid = waitpid(pid, &status, 0);
    printf("SHL-T: reaped pid=%d status=%d exitcode=%d\n",
           wpid, status, (status >> 8) & 0xff);
    printf("SHL-T: done\n");
    return 0;
}
