// sigtest.c — POSIX signal delivery end-to-end:
//   handler invocation via raise()/kill(), SIG_IGN, alarm(1),
//   sigprocmask pending-then-deliver, and SIGSEGV recovery via longjmp.
// Decls (minimal libc headers).
int printf(const char*, ...);
int puts(const char*);
int usleep(unsigned);
int getpid(void);
int kill(int pid, int sig);
int raise(int sig);
unsigned alarm(unsigned);
int pause(void);
typedef void (*sighandler_t)(int);
sighandler_t signal(int sig, sighandler_t handler);
int sigprocmask(int how, const unsigned* set, unsigned* old);
typedef int jmp_buf[6];
int setjmp(jmp_buf env);
void longjmp(jmp_buf env, int val);

#define SIGINT   2
#define SIGALRM  14
#define SIGUSR1  10
#define SIGUSR2  12
#define SIGSEGV  11
#define SIG_DFL  ((sighandler_t)0)
#define SIG_IGN  ((sighandler_t)1)
#define SIG_BLOCK   0
#define SIG_UNBLOCK 1

static volatile int usr1_hits, usr2_hits, alrm_hits, int_hits, segv_hits;
static jmp_buf jb;

static void on_usr1(int s) { (void)s; usr1_hits++; }
static void on_usr2(int s) { (void)s; usr2_hits++; }
static void on_alrm(int s) { (void)s; alrm_hits++; }
static void on_int(int s)  { (void)s; int_hits++; }
static void on_segv(int s) { (void)s; segv_hits++; longjmp(jb, 1); }

static int fails = 0;
static void check(int ok, const char* name) {
    printf("SIG: %s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

int main(void) {
    printf("SIG: start\n");

    // 1. Caught handler via raise() — delivered at syscall return.
    signal(SIGUSR1, on_usr1);
    raise(SIGUSR1);
    check(usr1_hits == 1, "raise USR1");

    // 2. kill(self) path.
    kill(getpid(), SIGUSR1);
    check(usr1_hits == 2, "kill USR1");

    // 3. SIG_IGN — pending bit set but handler never runs.
    signal(SIGUSR1, SIG_IGN);
    raise(SIGUSR1);
    check(usr1_hits == 2, "SIG_IGN");
    signal(SIGUSR1, on_usr1);

    // 4. ESRCH on bad pid.
    check(kill(9999, SIGUSR1) == -3, "ESRCH");

    // 5. alarm(1) — timer-driven delivery.
    signal(SIGALRM, on_alrm);
    alarm(1);
    for (int i = 0; i < 400 && !alrm_hits; i++) usleep(20000);
    check(alrm_hits == 1, "alarm(1)");

    // 6. sigprocmask: block USR2, raise (stays pending), unblock -> delivers.
    unsigned set = 1u << SIGUSR2, old;
    signal(SIGUSR2, on_usr2);
    sigprocmask(SIG_BLOCK, &set, &old);
    raise(SIGUSR2);
    check(usr2_hits == 0, "masked pending");
    sigprocmask(SIG_UNBLOCK, &set, 0);
    check(usr2_hits == 1, "unmask delivers");

    // 7. SIGSEGV handler + longjmp recovery.
    signal(SIGSEGV, on_segv);
    if (setjmp(jb) == 0) {
        *(volatile int*)0x00000010 = 42;   // deliberate fault
        check(0, "segv didn't fault");
    }
    check(segv_hits == 1, "SIGSEGV caught");

    // 8. raise(SIGINT) — same path ^C uses.
    signal(SIGINT, on_int);
    raise(SIGINT);
    check(int_hits == 1, "SIGINT");

    printf("SIG: %s\n", fails ? "FAILURES" : "done");
    return fails ? 1 : 0;
}
