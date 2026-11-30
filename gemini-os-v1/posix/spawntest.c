// spawntest — exercises SYS_SPAWN + SYS_WAIT + system() end-to-end.
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>

int main(void) {
    printf("=== spawn test ===\n");
    int pid = spawn("/APPS/LS.ELF", "/APPDATA");
    printf("spawn(LS) pid=%d\n", pid);
    if (pid > 0) {
        int st = -1;
        int w = waitpid(pid, &st, 0);
        printf("waitpid w=%d status=%d (want pid & 0)\n", w, st);
    }
    int bad = spawn("/APPS/NOPE.ELF", 0);
    printf("spawn(nope)=%d (want -1)\n", bad);
    int w2 = waitpid(12345, 0, 0);
    printf("waitpid(bogus)=%d (want -1)\n", w2);
    int rc = system("sjtest --noio");
    printf("system(sjtest) rc=%d (want 0)\n", rc);
    printf("SPAWNTEST done\n");
    return 0;
}
