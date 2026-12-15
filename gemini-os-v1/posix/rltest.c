// rltest.c — readline/interactive-mode bash observability rig, v2.
// Child execve's bash -i inheriting the CONSOLE fds (isatty(0)=true ->
// real readline path) with a TERM+TERMCAP environment so readline takes
// the smart-terminal redisplay path instead of the dumb reprint fallback.
// Parent injects keystrokes through SYS_KBD_INJECT — bytes enter the
// keyboard ring exactly as if typed. bash stdout mirrors to serial, so
// every byte readline emits is observable byte-for-byte.
// v2: warmup probes solve the ownership race — keys injected before
// bash's first read() have no stdin owner and fall to desktop windows.
#include <stdio.h>
#include <unistd.h>
#include <sys/wait.h>
#include <stdint.h>

static uint32_t kbd_inject(const char* buf, uint32_t len) {
    uint32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(83u), "b"(buf), "c"(len) : "memory");
    return ret;
}

static void feed(const char* s, unsigned settle_ms) {
    uint32_t n = 0;
    while (s[n]) n++;
    uint32_t w = kbd_inject(s, n);
    printf("RL-T: injected %u/%u bytes\n", w, n);
    usleep(settle_ms * 1000);
}

// The termcap entry matches the desktop console's CSI subset exactly:
// le = backspace, nd/right = CSI C, up = CSI A, down = CSI B,
// ce = CSI K, cl/ho = home + CSI 2 J, cm = row;col H. No insert/delete
// char caps — readline falls back to reprinting the tail, which the
// console renders fine.
static const char* tcentry =
    "gemini|gemini console:am:co#80:li#24:"
    "cr=^M:le=^H:nd=\\E[C:up=\\E[A:do=\\E[B:"
    "ce=\\E[K:cl=\\E[H\\E[2J:ho=\\E[H:cm=\\E[%i%d;%dH:";

int main(int argc, char** argv) {
    (void)argc; (void)argv;
    printf("RL-T: start\n");

    int pid = fork();
    if (pid == 0) {
        char* bargv[3];
        static char tbuf[400];
        bargv[0] = "bash";
        bargv[1] = "-i";
        bargv[2] = 0;
        // Build the env block: TERM must match the entry's first name for
        // the inline TERMCAP to be used (vendor termcap.c rule).
        char e0[] = "TERM=gemini";
        char e2[] = "HOME=/APPDATA";
        char e3[] = "PATH=/APPS";
        // TERM=gemini + inline entry
        char* envp[5];
        envp[0] = e0;
        // copy the entry into a writable buffer with the TERMCAP= prefix
        {
            static char e1[400];
            const char* pre = "TERMCAP=";
            int k = 0;
            while (pre[k]) { e1[k] = pre[k]; k++; }
            const char* q = tcentry;
            while (*q) { e1[k++] = *q++; }
            e1[k] = 0;
            envp[1] = e1;
        }
        envp[2] = e2;
        envp[3] = e3;
        envp[4] = 0;
        (void)tbuf;
        execve("/APPS/BASH.ELF", bargv, envp);
        printf("RL-T: execve FAILED\n");
        exit(127);
    }
    printf("RL-T: spawned pid=%d, settling\n", pid);

    // Warmup: probe lines until bash has claimed stdin ownership. The
    // first keys go to windows (harmless \n there), later ones execute.
    for (int i = 0; i < 20; i++) {
        feed("echo warmup\n", 1500);
    }

    // 1. basic interactive exec + arithmetic — expect output "rl-42"
    feed("echo rl-$((40+2))\n", 4000);
    // 2. up-arrow history recall + enter — expect a second "rl-42"
    feed("\x1b[A\n", 4000);
    // 3. erase editing: type "echo eX", BS, "dit-ok" -> "echo edit-ok"
    feed("echo eX\x7f" "dit-ok\n", 4000);
    // 4. ctrl+U line kill: garbage discarded, expect "ku-ok"
    feed("garbage\x15" "echo ku-ok\n", 4000);
    // 5. tab completion: /APPS/QJ<TAB> should expand to QJS.ELF
    feed("echo /APPS/QJ\x09\n", 4000);
    // 6. ctrl+A/ctrl+E insertion — expect "bash: Xecho: command not found"
    feed("echo mid\x01" "X\x05" "Y\n", 4000);
    // 7. left-arrow editing: type "echo ugh", 3x LEFT, BS, then \n ->
    //    erases one char mid-line; expect bash error or garbled output —
    //    evidence is in the redisplay bytes themselves.
    feed("echo ugh\x1b[D\x1b[D\x1b[D\x7f\n", 4000);
    // 8. typeahead: keys injected while an external command runs must
    //    survive the stdin-release window — ls of /APPS is multi-second
    //    under TCG, so a 600ms-later injection lands mid-command.
    //    Expect both ta-one and ta-two in the output (pre-fix: lost).
    feed("ls /APPS > /dev/null\n", 600);
    feed("echo ta-one\n", 3500);
    feed("ls /APPS > /dev/null\n", 600);
    feed("echo ta-two\n", 3500);
    // 9. exit
    feed("exit\n", 2000);

    int status = 0;
    int wpid = waitpid(pid, &status, 0);
    printf("RL-T: reaped pid=%d status=%d exitcode=%d\n",
           wpid, status, (status >> 8) & 0xff);
    printf("RL-T: done\n");
    return 0;
}
