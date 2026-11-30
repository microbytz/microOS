// sh — a small POSIX-style shell for Gemini OS.
//   Builtins: cd pwd echo exit help
//   Anything else resolves as a program: name, /APPS/name, /APPS/NAME.ELF.
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>

static int spawn_and_wait(const char* prog, const char* args) {
    int pid = spawn(prog, args);
    if (pid < 0) {
        char cand[96];
        snprintf(cand, sizeof(cand), "/APPS/%s", prog);
        pid = spawn(cand, args);
        if (pid < 0) {
            snprintf(cand, sizeof(cand), "/APPS/%s.ELF", prog);
            pid = spawn(cand, args);
            if (pid < 0) {
                // Case-insensitive filesystem names: try uppercase too.
                char up[48];
                unsigned i = 0;
                for (; prog[i] && i < sizeof(up) - 5; i++)
                    up[i] = (prog[i] >= 'a' && prog[i] <= 'z') ? prog[i] - 32 : prog[i];
                up[i] = 0;
                snprintf(cand, sizeof(cand), "/APPS/%s.ELF", up);
                pid = spawn(cand, args);
            }
        }
    }
    if (pid < 0) {
        printf("sh: %s: command not found\n", prog);
        return -1;
    }
    int status = 0;
    waitpid(pid, &status, 0);
    return status;
}

int main(void) {
    printf("Gemini sh — 'help' for builtins, 'exit' to quit\n");
    char line[160];
    for (;;) {
        char cwd[64];
        if (getcwd(cwd, sizeof(cwd)) == 0) cwd[0] = 0;
        printf("%s $ ", cwd[0] ? cwd : "/");
        fflush((FILE*)0);
        if (!fgets(line, sizeof(line), stdin)) break;
        char* nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char* p = line;
        while (*p == ' ') p++;
        if (!*p) continue;
        // Split first word from the rest.
        char* args = strchr(p, ' ');
        if (args) {
            *args++ = 0;
            while (*args == ' ') args++;
            if (!*args) args = 0;
        }
        if (!strcmp(p, "exit") || !strcmp(p, "quit")) break;
        if (!strcmp(p, "help")) {
            printf("builtins: cd pwd echo exit help\n");
            printf("programs: anything in /APPS (ls duk task filetest ...)\n");
            continue;
        }
        if (!strcmp(p, "pwd")) { printf("%s\n", cwd[0] ? cwd : "/"); continue; }
        if (!strcmp(p, "cd")) {
            if (chdir(args ? args : "/") < 0) printf("cd: %s: no such directory\n", args ? args : "/");
            continue;
        }
        if (!strcmp(p, "echo")) { printf("%s\n", args ? args : ""); continue; }
        int rc = spawn_and_wait(p, args);
        if (rc > 0) printf("[exit %d]\n", rc);
    }
    printf("sh: bye\n");
    return 0;
}
