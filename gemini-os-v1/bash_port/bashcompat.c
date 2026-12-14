/* bashcompat.c - gemlibc shims for functions bash needs that are missing.
   Policy: correct semantics where possible, harmless stubs where the
   feature is meaningless on gemini (job control, ownership, rlimits). */
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <signal.h>
#include <time.h>
#include <utime.h>
#include <stdarg.h>

extern char** environ;
extern int execve(const char*, char**, char**);
extern int execvp(const char*, char* const*);

pid_t getppid(void) { return 1; }          /* init-ish: never a real parent chain */
pid_t getpgrp(void) { return getpid(); }
int setpgid(pid_t pid, pid_t pgid) { (void)pid; (void)pgid; return 0; }
pid_t setsid(void) { return getpid(); }
int killpg(int pgrp, int sig) { return kill(pgrp, sig); }

char* ttyname(int fd) { return isatty(fd) ? (char*)"/dev/console" : (char*)0; }
int cfsetispeed(void* t, unsigned long s) { (void)t; (void)s; return 0; }
int cfsetospeed(void* t, unsigned long s) { (void)t; (void)s; return 0; }

pid_t wait3(int* status, int options, void* rusage) { (void)rusage; return waitpid(-1, status, options); }
pid_t wait4(pid_t pid, int* status, int options, void* rusage) { (void)rusage; return waitpid(pid, status, options); }

int mkfifo(const char* path, int mode) { (void)path; (void)mode; errno = ENOSYS; return -1; }
int readlink(const char* path, char* buf, size_t n) { (void)path; (void)buf; (void)n; errno = EINVAL; return -1; }
int chown(const char* path, int owner, int group) { (void)path; (void)owner; (void)group; return 0; }
int fchown(int fd, int owner, int group) { (void)fd; (void)owner; (void)group; return 0; }
int lchown(const char* path, int owner, int group) { (void)path; (void)owner; (void)group; return 0; }
int utime(const char* path, const struct utimbuf* times) { (void)path; (void)times; return 0; }
int utimes(const char* path, const void* times) { (void)path; (void)times; return 0; }

int execv(const char* path, char* const argv[]) { return execve(path, (char**)argv, environ); }
int execlp(const char* file, const char* arg0, ...) {
    /* simplistic: collect up to 16 args, then execvp */
    va_list ap; char* argv[17]; int n = 0;
    va_start(ap, arg0);
    const char* a = arg0;
    while (a && n < 16) { argv[n++] = (char*)a; a = va_arg(ap, const char*); }
    argv[n] = 0;
    va_end(ap);
    return execvp(file, argv);
}
int execl(const char* path, const char* arg0, ...) {
    va_list ap; char* argv[17]; int n = 0;
    va_start(ap, arg0);
    const char* a = arg0;
    while (a && n < 16) { argv[n++] = (char*)a; a = va_arg(ap, const char*); }
    argv[n] = 0;
    va_end(ap);
    return execv(path, argv);
}
int execle(const char* path, const char* arg0, ...) {
    va_list ap; char* argv[17]; int n = 0;
    va_start(ap, arg0);
    const char* a = arg0;
    while (a && n < 16) { argv[n++] = (char*)a; a = va_arg(ap, const char*); }
    argv[n] = 0;
    /* envp would follow the NULL in a real execle; ignore it */
    va_end(ap);
    return execv(path, argv);
}
int execvpe(const char* file, char* const argv[], char* const envp[]) {
    (void)envp; return execvp(file, (char**)argv);
}

int putenv(char* s) {
    /* leverage setenv: split at first = */
    char* eq = strchr(s, '=');
    if (!eq) return -1;
    char name[256];
    size_t n = (size_t)(eq - s);
    if (n >= sizeof(name)) return -1;
    memcpy(name, s, n); name[n] = 0;
    return setenv(name, eq + 1, 1);
}

struct utsname_local { char sysname[65]; char nodename[65]; char release[65]; char version[65]; char machine[65]; };
int uname(void* buf) {
    struct utsname_local* u = (struct utsname_local*)buf;
    strcpy(u->sysname, "Gemini");
    strcpy(u->nodename, "gemini");
    strcpy(u->release, "1.0");
    strcpy(u->version, "gemini os");
    strcpy(u->machine, "i686");
    return 0;
}
int gethostname(char* name, size_t len) {
    const char* h = "gemini";
    if (len < 7) { errno = ENAMETOOLONG; return -1; }
    strcpy(name, h);
    return 0;
}

int getdtablesize(void) { return 256; }

int getrlimit(int res, struct rlimit* rlim) {
    (void)res;
    if (rlim) { rlim->rlim_cur = RLIM_INFINITY; rlim->rlim_max = RLIM_INFINITY; }
    return 0;
}
int setrlimit(int res, const struct rlimit* rlim) { (void)res; (void)rlim; return 0; }
int ulimit_cmd_unused(void);
/* ulimit removed: bash ulimit.def provides its own fallback */

int getrusage(int who, struct rusage* ru) {
    (void)who;
    if (ru) memset(ru, 0, sizeof(*ru));
    return 0;
}

int sigsuspend(const void* mask) { (void)mask; return pause(); }
int sigpending(void* set) { (void)set; return 0; }
int siginterrupt(int sig, int flag) { (void)sig; (void)flag; return 0; }

int statfs(const char* path, void* buf) { (void)path; (void)buf; errno = ENOSYS; return -1; }
int statvfs(const char* path, void* buf) { (void)path; memset(buf, 0, 88); return 0; }

struct group* getgrgid(unsigned gid) { (void)gid; return 0; }
struct group* getgrnam(const char* name) { (void)name; return 0; }

/* nl_types catalog stubs — NLS disabled anyway */
typedef int nl_catd_t;
int catopen(const char* a, int b) { (void)a; (void)b; return -1; }
char* catgets(int c, int s, int n, const char* msg) { (void)c; (void)s; (void)n; return (char*)msg; }
int catclose(int c) { (void)c; return 0; }

/* posix sigaction translation: gemlibc libc.c provides the non-standard
   int sigaction(int sig, handler, oldhandler*) — call it after undefining
   the macro redirect. */
#ifdef sigaction
#undef sigaction
#endif
extern int sigaction(int sig, void* handler, void** old);

struct sigaction_gem;  /* unused */

int bash_posix_sigaction(int sig, const struct bash_posix_sigaction* act, struct bash_posix_sigaction* old) {
    void* oldh = 0;
    int rc;
    if (!act) {
        if (old) { old->sa_handler = 0; old->sa_mask = 0; old->sa_flags = 0; }
        return 0;
    }
    rc = sigaction(sig, (void*)act->sa_handler, &oldh);
    if (old) {
        old->sa_handler = (void (*)(int))oldh;
        old->sa_mask = 0;
        old->sa_flags = 0;
    }
    return rc;
}

int setuid(int u) { (void)u; return 0; }
int setgid(int g) { (void)g; return 0; }

/* pselect as select wrapper — timeout form used by readline; ignoring the
   sigmask is safe since gemini signal masking is coarse anyway */
int pselect(int nfds, void* rfds, void* wfds, void* efds, const void* ts, const void* sigmask) {
    (void)sigmask;
    struct timeval tv;
    struct timeval* tvp = 0;
    if (ts) {
        const struct { long tv_sec; long tv_nsec; }* t = ts;
        tv.tv_sec = t->tv_sec;
        tv.tv_usec = t->tv_nsec / 1000;
        tvp = &tv;
    }
    return select(nfds, rfds, wfds, efds, tvp);
}

/* signal names — gemlibc has neither sys_siglist nor strsignal */
static char sig_names_storage[32][16];
static int sig_names_init = 0;
char* sys_siglist[33];

static void sig_names_fill(void) {
    static const char* known[32] = {
        "0","SIGHUP","SIGINT","SIGQUIT","SIGILL","SIGTRAP","SIGABRT","SIGBUS",
        "SIGFPE","SIGKILL","SIGUSR1","SIGSEGV","SIGUSR2","SIGPIPE","SIGALRM","SIGTERM",
        "SIGSTKFLT","SIGCHLD","SIGCONT","SIGSTOP","SIGTSTP","SIGTTIN","SIGTTOU","SIGURG",
        "SIGXCPU","SIGXFSZ","SIGVTALRM","SIGPROF","SIGWINCH","SIGIO","SIGPWR","SIGSYS"
    };
    int i;
    for (i = 0; i < 32; i++) {
        strcpy(sig_names_storage[i], known[i]);
        sys_siglist[i] = sig_names_storage[i];
    }
    sys_siglist[32] = 0;
    sig_names_init = 1;
}

char* strsignal(int sig) {
    if (!sig_names_init) sig_names_fill();
    if (sig < 0 || sig >= 32) return (char*)"unknown signal";
    return sig_names_storage[sig];
}

/* pause: gemlibc provides it */


int tcflow(int fd, int action) { (void)fd; (void)action; return 0; }
