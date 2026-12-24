#ifndef GEMINI_SYSTEM_H
#define GEMINI_SYSTEM_H

#include <stdint.h>
#include "gemkit.h"
#include "errors.h"

// RTC layout is fixed by the kernel ABI. year is the full calendar year and
// month/day are one-based.
typedef struct {
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
    uint8_t reserved;
    uint32_t unix_time;
} gk_rtc_time_t;

// Must match sys_proc_ent_t in syscall.h.
typedef struct {
    uint32_t pid;
    uint8_t state;
    uint8_t is_user;
    uint8_t pad[2];
    char name[32];
} gk_proc_ent_t;

typedef struct {
    uint32_t utime;
    uint32_t stime;
    uint32_t cutime;
    uint32_t cstime;
} gk_tms_t;

typedef struct {
    uint32_t seconds;
    uint32_t microseconds;
} gk_timeval_t;

static inline int32_t gk_abi_version(void) {
    return (int32_t)gk_syscall0(GK_SYS_ABI_VERSION);
}

static inline uint32_t gk_abi_version_major(uint32_t version) {
    return version >> 16;
}

static inline uint32_t gk_abi_version_minor(uint32_t version) {
    return version & 0xffffu;
}

static inline int32_t gk_capabilities(uint32_t word_index) {
    return (int32_t)gk_syscall5(GK_SYS_CAPABILITIES, word_index, 0, 0, 0, 0);
}

// Convenience predicate for capability bits in word zero.
static inline int gk_has_capability(uint32_t mask) {
    int32_t word = gk_capabilities(0);
    return word >= 0 && (((uint32_t)word & mask) == mask);
}

static inline int32_t gk_fork(void) {
    return (int32_t)gk_syscall0(GK_SYS_FORK);
}

static inline int32_t gk_wait(uint32_t pid) {
    return (int32_t)gk_syscall5(GK_SYS_WAIT, pid, 0, 0, 0, 0);
}

// Wait for any child. On success the reaped child pid is stored in pid_out
// when the pointer is non-null; the return value is the child exit code.
static inline int32_t gk_wait_any(uint32_t* pid_out) {
    return (int32_t)gk_syscall5(GK_SYS_WAIT, 0xFFFFFFFFu, GK_PTR32(pid_out), 0, 0, 0);
}

static inline int32_t gk_execve(const char* path, char* const argv[], char* const envp[]) {
    return (int32_t)gk_syscall5(GK_SYS_EXECVE,
        GK_PTR32(path), GK_PTR32(argv),
        GK_PTR32(envp), 0, 0);
}

static inline int32_t gk_kill(uint32_t pid, uint32_t signal) {
    return (int32_t)gk_syscall5(GK_SYS_KILL, pid, signal, 0, 0, 0);
}

static inline uint32_t gk_getpid(void) {
    return gk_syscall0(GK_SYS_GETPID);
}

static inline void gk_yield(void) {
    gk_syscall0(GK_SYS_PROCESS_YIELD);
}

// Low-level process memory primitives. Most applications should use malloc;
// these are provided for runtimes and allocators.
static inline uint32_t gk_mem_alloc(uint32_t bytes) {
    return gk_syscall1(GK_SYS_MEM_ALLOC, bytes);
}

static inline int32_t gk_sbrk(int32_t increment) {
    return (int32_t)gk_syscall1(GK_SYS_SBRK, (uint32_t)increment);
}

static inline uint32_t gk_times(gk_tms_t* times) {
    return gk_syscall5(GK_SYS_TIMES, GK_PTR32(times), 0, 0, 0, 0);
}

static inline int32_t gk_gettimeofday(gk_timeval_t* time) {
    return (int32_t)gk_syscall5(GK_SYS_GETTIMEOFDAY,
        GK_PTR32(time), 0, 0, 0, 0);
}

static inline int32_t gk_spawn(const char* path, const char* args) {
    return (int32_t)gk_syscall5(GK_SYS_SPAWN,
        GK_PTR32(path), GK_PTR32(args), 0, 0, 0);
}

static inline int32_t gk_spawn2(const char* path, const char* args,
                                int in_fd, int out_fd) {
    return (int32_t)gk_syscall5(GK_SYS_SPAWN2,
        GK_PTR32(path), GK_PTR32(args),
        (uint32_t)in_fd, (uint32_t)out_fd, 0);
}

static inline int32_t gk_spawn3(const char* path, const char* args,
                                int in_fd, int out_fd, int err_fd) {
    return (int32_t)gk_syscall5(GK_SYS_SPAWN3,
        GK_PTR32(path), GK_PTR32(args),
        (uint32_t)in_fd, (uint32_t)out_fd, (uint32_t)err_fd);
}

static inline int32_t gk_stdin_release(void) {
    return (int32_t)gk_syscall0(GK_SYS_STDIN_RELEASE);
}

static inline int32_t gk_thread_create(void* entry, void* arg, void* ustack_top) {
    return (int32_t)gk_syscall5(GK_SYS_THREAD_CREATE,
        GK_PTR32(entry), GK_PTR32(arg),
        GK_PTR32(ustack_top), 0, 0);
}

static inline int32_t gk_proc_list(gk_proc_ent_t* entries, uint32_t max_entries) {
    return (int32_t)gk_syscall5(GK_SYS_PROC_LIST,
        GK_PTR32(entries), max_entries, 0, 0, 0);
}

static inline int32_t gk_rtc_read(gk_rtc_time_t* rtc) {
    return (int32_t)gk_syscall5(GK_SYS_RTC_TIME,
        GK_PTR32(rtc), 0, 0, 0, 0);
}

static inline int32_t gk_isatty(int fd) {
    return (int32_t)gk_syscall5(GK_SYS_ISATTY, (uint32_t)fd, 0, 0, 0, 0);
}

// handler is GK_SIG_DFL, GK_SIG_IGN, or a user-space function address stored
// as an integer because the ABI does not type function pointers.
static inline int32_t gk_sigaction(uint32_t signal, uint32_t handler, uint32_t* old_handler) {
    return (int32_t)gk_syscall5(GK_SYS_SIGACTION, signal, handler,
        GK_PTR32(old_handler), 0, 0);
}

static inline int32_t gk_sigprocmask(uint32_t how, const uint32_t* set, uint32_t* old_set) {
    return (int32_t)gk_syscall5(GK_SYS_SIGPROCMASK, how,
        GK_PTR32(set), GK_PTR32(old_set), 0, 0);
}

static inline int32_t gk_alarm(uint32_t seconds) {
    return (int32_t)gk_syscall1(GK_SYS_ALARM, seconds);
}

static inline int32_t gk_pause(void) {
    return (int32_t)gk_syscall0(GK_SYS_PAUSE);
}

// The terminal attribute ABI currently exposes only the local-flag word.
// Use the GK_TTY_ISIG/GK_TTY_ICANON/GK_TTY_ECHO bits.
static inline int32_t gk_tcgetattr(int fd, uint32_t* lflag) {
    return (int32_t)gk_syscall5(GK_SYS_TCGETATTR, (uint32_t)fd,
        GK_PTR32(lflag), 0, 0, 0);
}

static inline int32_t gk_tcsetattr(int fd, uint32_t action, const uint32_t* lflag) {
    return (int32_t)gk_syscall5(GK_SYS_TCSETATTR, (uint32_t)fd, action,
        GK_PTR32(lflag), 0, 0);
}

#endif
