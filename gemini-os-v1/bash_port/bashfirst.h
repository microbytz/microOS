/* bashfirst.h - forced-include prelude (-include) for the bash port:
   signal numbers, posix types and macros bash expects that gemlibc lacks. */
#ifndef GEMINI_BASHFIRST_H
#define GEMINI_BASHFIRST_H

#include <sys/types.h>
#include <signal.h>
#include <setjmp.h>
#include <time.h>
#include <stdint.h>
#include <stddef.h>

/* signals gemlibc doesn't define — assign numbers above the real range;
   they simply never fire on gemini. */
#ifndef SIGWINCH
#define SIGWINCH 28
#endif
#ifndef SIGTTIN
#define SIGTTIN 21
#endif
#ifndef SIGTTOU
#define SIGTTOU 22
#endif
#ifndef SIGURG
#define SIGURG 23
#endif
#ifndef SIGIO
#define SIGIO 29
#endif
#ifndef SIGBUS
#define SIGBUS 30
#endif
#ifndef SIGTRAP
#define SIGTRAP 5
#endif
#ifndef SIGSYS
#define SIGSYS 31
#endif
#ifndef SIGXCPU
#define SIGXCPU 24
#endif
#ifndef SIGXFSZ
#define SIGXFSZ 25
#endif
#ifndef SIGVTALRM
#define SIGVTALRM 26
#endif
#ifndef SIGPROF
#define SIGPROF 27
#endif
#ifndef SIGPOLL
#define SIGPOLL SIGIO
#endif
#ifndef NSIG
#define NSIG 32
#endif

/* posix signal types gemlibc lacks */
typedef uint32_t sigset_t;
int sigprocmask(int how, const sigset_t* set, sigset_t* old);

#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2

static inline int sigemptyset(sigset_t* s) { *s = 0; return 0; }
static inline int sigfillset(sigset_t* s) { *s = 0xFFFFFFFFu; return 0; }
static inline int sigaddset(sigset_t* s, int sig) { *s |= (1u << sig); return 0; }
static inline int sigdelset(sigset_t* s, int sig) { *s &= ~(1u << sig); return 0; }
static inline int sigismember(const sigset_t* s, int sig) { return (*s & (1u << sig)) ? 1 : 0; }

/* gemlibc sigaction is non-standard (takes the handler directly). The macro
   below rewrites both `struct sigaction` and `sigaction(...)` to the
   bash_posix names — so the struct tag and the function share one name. */
struct bash_posix_sigaction {
    void (*sa_handler)(int);
    sigset_t sa_mask;
    int sa_flags;
    void (*sa_sigaction)(int, void*, void*);
};
#define SA_RESTART 1
#define SA_SIGINFO 4
#define SA_NOCLDSTOP 8
#define SA_NODEFER 0x10
#define SA_RESETHAND 0x20
#define SA_ONSTACK 0x40
#define sigaction bash_posix_sigaction
int bash_posix_sigaction(int, const struct bash_posix_sigaction*, struct bash_posix_sigaction*);

/* gemlibc has setjmp/longjmp only */
#ifndef sigsetjmp
#define sigsetjmp(env, savemask) ((void)(savemask), setjmp(env))
#define siglongjmp(env, val) longjmp(env, val)
#define sigjmp_buf jmp_buf
#endif

/* terminal window size — defined once here so every consumer sees it */
#include <sys/termios.h>

/* stat macros gemlibc lacks */
#ifndef S_ISFIFO
#define S_ISFIFO(m) 0
#endif
#ifndef S_ISBLK
#define S_ISBLK(m) 0
#endif
#ifndef S_ISSOCK
#define S_ISSOCK(m) 0
#endif
#ifndef S_ISCHR
#define S_ISCHR(m) 0
#endif
#ifndef S_ISDIR
#define S_ISDIR(m) (((m) & 0170000) == 0040000)
#endif
#ifndef S_ISREG
#define S_ISREG(m) (((m) & 0170000) == 0100000)
#endif

/* prototypes gemlibc doesn't publish in its headers */
pid_t getppid(void);
char* ttyname(int fd);
int readlink(const char*, char*, size_t);
int kill(int, int);
int siginterrupt(int, int);
int getdtablesize(void);
int cfsetispeed(void*, unsigned long);
int cfsetospeed(void*, unsigned long);
pid_t wait3(int*, int, void*);
pid_t wait4(pid_t, int*, int, void*);

/* more stat bits */
#ifndef S_ISUID
#define S_ISUID 04000
#endif
#ifndef S_ISGID
#define S_ISGID 02000
#endif
#ifndef S_ISVTX
#define S_ISVTX 01000
#endif

/* multibyte disabled but the macro must exist */
#ifndef MB_CUR_MAX
#define MB_CUR_MAX 1
#endif

/* more missing prototypes */
int chown(const char*, int, int);
int setuid(int);
int setgid(int);
ssize_t write(int, const void*, size_t);
int pselect(int, void*, void*, void*, const void*, const void*);

#ifndef ENAMETOOLONG
#define ENAMETOOLONG 36
#endif
#ifndef NSIG
#define NSIG 32
#endif
char* strsignal(int);
int pause(void);

#include <sys/select.h>
int gethostname(char*, size_t);
/* select comes from sys/select.h */
int tcflow(int, int);

#endif
