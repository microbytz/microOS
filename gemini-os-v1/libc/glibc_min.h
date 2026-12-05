// gemlibc — minimal libc for Gemini OS POSIX apps.
// Syscall numbers must match kernel syscall.h.
#ifndef GLIBC_MIN_H
#define GLIBC_MIN_H

#include <stdint.h>

#define SYS_PROCESS_SLEEP 11
#define SYS_PROCESS_EXIT 12
#define SYS_SBRK         22
#define SYS_GETPID       23
#define SYS_WRITE        24
#define SYS_READ         25   // Phase 2
#define SYS_OPEN         26   // Phase 3
#define SYS_CLOSE        27   // Phase 3
#define SYS_LSEEK        28   // Phase 3
#define SYS_ISATTY       29   // Phase 2
#define SYS_FSTAT        30   // Phase 4
#define SYS_STAT         31   // Phase 4
#define SYS_UNLINK       32   // Phase 4
#define SYS_MKDIR        33   // Phase 4
#define SYS_GETCWD       34   // Phase 4
#define SYS_CHDIR        35   // Phase 4
#define SYS_TIMES        36   // Phase 5
#define SYS_GETTIMEOFDAY 37   // Phase 5
#define SYS_KILL         38   // Phase 5
#define SYS_FORK         39   // stub -ENOSYS
#define SYS_EXECVE       40   // stub -ENOSYS
#define SYS_WAIT         41   // stub -ENOSYS
#define SYS_GETDENTS     42
#define SYS_PIPE         43
#define SYS_DUP2         44
#define SYS_FTRUNCATE    45
#define SYS_TRUNCATE     46
#define SYS_SPAWN        47   // spawn(path, args) -> pid; SYS_WAIT reaps
#define SYS_SOCK_SOCKET  48
#define SYS_SOCK_CONNECT 49
#define SYS_SOCK_SEND    50
#define SYS_SOCK_RECV    51
#define SYS_SOCK_DNS     52
#define SYS_SOCK_BIND    53
#define SYS_SOCK_LISTEN  54
#define SYS_SOCK_ACCEPT  55
#define SYS_SOCK_SENDTO  56
#define SYS_SOCK_RECVFROM 57
#define SYS_SOCK_GETNAME 58
#define SYS_SOCK_SHUTDOWN 59
#define SYS_SOCK_SELECT  60
#define SYS_RENAME       61
#define SYS_SOCK_TLS_CONNECT 62
#define SYS_SIGACTION    63
#define SYS_SIGRETURN    64
#define SYS_SIGPROCMASK  65
#define SYS_ALARM        66
#define SYS_PAUSE        67
#define SYS_THREAD_CREATE 68
#define SYS_SPAWN2       69
#define SYS_STDIN_RELEASE 70
#define SYS_RMDIR        76
#define SYS_SPAWN3       80   // spawn2 + stderr graft (5th arg in edi)

// Signal numbers (Linux i386 values).
#define SIGHUP     1
#define SIGINT     2
#define SIGQUIT    3
#define SIGILL     4
#define SIGTRAP    5
#define SIGABRT    6
#define SIGBUS     7
#define SIGFPE     8
#define SIGKILL    9
#define SIGUSR1    10
#define SIGSEGV    11
#define SIGUSR2    12
#define SIGPIPE    13
#define SIGALRM    14
#define SIGTERM    15
#define SIGSTKFLT  16
#define SIGCHLD    17
#define SIGCONT    18
#define SIGSTOP    19
#define SIGTSTP    20
#define SIGTTIN    21
#define SIGTTOU    22
#define SIGURG     23
#define SIGXCPU    24
#define SIGXFSZ    25
#define SIGVTALRM  26
#define SIGPROF    27
#define SIGWINCH   28
#define SIGIO      29
#define SIGPWR     30
#define SIGSYS     31
#define NSIG       32
#define SIG_BLOCK   0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2
typedef void (*sighandler_t)(int);
#define SIG_DFL ((sighandler_t)0)
#define SIG_IGN ((sighandler_t)1)
#define SIG_ERR ((sighandler_t)-1)
typedef uint32_t sigset_t;

// open() flags (Linux i386 values)
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR   2
#define O_CREAT  0x40
#define O_EXCL   0x80
#define O_TRUNC  0x200
#define O_APPEND 0x400
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

static inline uint32_t __syscall0(uint32_t n) {
    uint32_t r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n) : "memory");
    return r;
}
static inline uint32_t __syscall1(uint32_t n, uint32_t a) {
    uint32_t r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a) : "memory");
    return r;
}
static inline uint32_t __syscall2(uint32_t n, uint32_t a, uint32_t b) {
    uint32_t r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b) : "memory");
    return r;
}
static inline uint32_t __syscall3(uint32_t n, uint32_t a, uint32_t b, uint32_t c) {
    uint32_t r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}
static inline uint32_t __syscall4(uint32_t n, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    uint32_t r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d) : "memory");
    return r;
}
static inline uint32_t __syscall5(uint32_t n, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) {
    uint32_t r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e) : "memory");
    return r;
}

#endif
