#include <gemini/gemini.h>
#include <sys/wait.h>

static void report(const char *s) {
    unsigned n = 0; while (s[n]) ++n;
    gk_write(1, s, n);
}
int main(int argc, char **argv) {
    if (argc > 1) {
        GK_DEBUG_POINT("first", 11);
        GK_DEBUG_POINT("second", 22);
        GK_BREAK("break", 33);
        return 0;
    }
    int pid = gk_debug_spawn("/APPS/DEBUGTEST.ELF", "child", -1, -1, -1);
    if (pid < 0) goto fail;
    for (int expected = 11; expected <= 33; expected += 11) {
        gk_debug_info_t info;
        unsigned limit = 500;
        while (limit--) {
            if (gk_debug_status(pid, &info) < 0) goto fail;
            if (info.stopped) break;
            gk_sleep_ms(50);
        }
        if (!info.stopped || info.value != expected) goto fail;
        if (gk_debug_resume(pid, expected == 11) < 0) goto fail;
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status)) goto fail;
    report("DEBUGTEST:passed\n");
    return 0;
fail:
    report("DEBUGTEST:failed\n");
    return 1;
}
