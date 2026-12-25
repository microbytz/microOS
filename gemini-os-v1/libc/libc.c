// gemlibc — minimal libc core: c_start, string/memory ops, sbrk-based malloc,
// stdio-lite (write/puts/putchar/printf subset). All I/O goes through
// SYS_READ/SYS_WRITE file descriptors; fd 1/2 land on the kernel serial
// console until a real TTY exists.

#include "glibc_min.h"
#include "stdio.h"
#include "stdarg.h"
#include "fcntl.h"
#include "unistd.h"
#include "stdlib.h"
#include "time.h"
#include "netdb.h"
#include "termios.h"
#include <stdint.h>

char* strchr(const char* s, int c);   // defined below; used by strspn/strpbrk

#include "errno.h"
int errno;   // set to -ret when a syscall wrapper fails
// 16-byte header: keeps every payload 8-aligned (sbrk bases are page-aligned).
// mruby word-boxing tags object pointers in the low 3 bits, so 4-mod-8
// allocations are fatal there.
typedef struct blk { uint32_t size, free; struct blk* next; uint32_t pad; } blk_t;

// ---------------- entry ----------------
extern int main(int argc, char** argv, char** envp);
char** environ;
void __main(void) {}   // MinGW emits a call to __main for CRT ctor init — stub

void c_start(uint32_t* sp) {
    int argc = (int)sp[0];
    char** argv = (char**)&sp[1];
    char** envp = argv + argc + 1;
    environ = envp;
    // The linker collects constructors in the executable text segment.
    extern void (*__CTOR_LIST__[])(void);
    for (unsigned i = 1; i < 4096 && __CTOR_LIST__[i]; ++i)
        __CTOR_LIST__[i]();
    int rc = main(argc, argv, envp);
    __syscall1(SYS_PROCESS_EXIT, (uint32_t)rc);
    for (;;) {}
}

// ---------------- string ----------------
int strlen(const char* s) { int n = 0; while (s[n]) n++; return n; }
void* memcpy(void* d, const void* s, unsigned n) {
    uint8_t* dd = d; const uint8_t* ss = s;
    for (unsigned i = 0; i < n; i++) dd[i] = ss[i];
    return d;
}
void* memset(void* d, int c, unsigned n) {
    uint8_t* dd = d;
    for (unsigned i = 0; i < n; i++) dd[i] = (uint8_t)c;
    return d;
}
int strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
int strncmp(const char* a, const char* b, unsigned n) {
    for (unsigned i = 0; i < n; i++) {
        if (a[i] != b[i] || !a[i]) return (unsigned char)a[i] - (unsigned char)b[i];
    }
    return 0;
}
char* strcpy(char* d, const char* s) { char* r = d; while ((*d++ = *s++)) {} return r; }
char* strncpy(char* d, const char* s, unsigned n) {
    char* r = d;
    unsigned i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return r;
}
int atoi(const char* s) {
    int v = 0, neg = 0;
    if (*s == '-') { neg = 1; s++; }
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return neg ? -v : v;
}

// ---------------- io ----------------
// write(fd, buf, len) — real syscall; fd 1/2 land on the serial console.
int write(int fd, const void* buf, unsigned len) {
    int r = (int)__syscall3(SYS_WRITE, (uint32_t)fd, (uint32_t)buf, len);
    if (r < 0) errno = -r;
    return r;
}
// read(fd, buf, len) — blocks: kernel returns -EAGAIN when stdin is empty,
// so we sleep one tick and retry until data (or error/EOF) arrives.
int read(int fd, void* buf, unsigned len) {
    for (;;) {
        int n = (int)__syscall3(SYS_READ, (uint32_t)fd, (uint32_t)buf, len);
        if (n != -11) { if (n < 0) errno = -n; return n; }
        __syscall1(SYS_PROCESS_SLEEP, 1);
    }
}
int isatty(int fd) { return (int)__syscall1(SYS_ISATTY, (uint32_t)fd); }
static int chk(int r) { if (r < 0) errno = -r; return r; }
int open(const char* path, int flags, ...) {
    return chk((int)__syscall3(SYS_OPEN, (uint32_t)path, (uint32_t)flags, 0));
}
int close(int fd) { return chk((int)__syscall1(SYS_CLOSE, (uint32_t)fd)); }
int lseek(int fd, int off, int whence) {
    return chk((int)__syscall3(SYS_LSEEK, (uint32_t)fd, (uint32_t)off, (uint32_t)whence));
}

// FILE-lite: a plain fd so real code paths work (fopen returns FILE*).
typedef int FILE;
static FILE __stdin_v, __stdout_v, __stderr_v;
FILE *stdin = &__stdin_v, *stdout = &__stdout_v, *stderr = &__stderr_v;
static int fileno_of(FILE* f) {
    if (f == stdin) return 0;
    if (f == stdout) return 1;
    if (f == stderr) return 2;
    return (int)(intptr_t)f;
}
// Per-fd EOF indicator for feof() — set on a short read, cleared on seek/pushback.
static char eof_flag[16];
static void fd_eof(int fd, int v) { if (fd >= 0 && fd < 16) eof_flag[fd] = (char)v; }
FILE* fdopen(int fd, const char* mode) { (void)mode; return (FILE*)fd; }

FILE* fopen(const char* path, const char* mode) {
    int flags = 0;
    if (mode[0] == 'r') flags = mode[1] == '+' ? O_RDWR : 0;
    else if (mode[0] == 'w') flags = O_WRONLY | O_CREAT | O_TRUNC;
    else if (mode[0] == 'a') flags = O_WRONLY | O_CREAT | O_APPEND;
    int fd = open(path, flags);
    if (fd >= 0 && fd < 16) eof_flag[fd] = 0;
    return fd < 0 ? 0 : (FILE*)(intptr_t)fd;
}
int fclose(FILE* f) { return close(fileno_of(f)); }
unsigned fread(void* p, unsigned sz, unsigned n, FILE* f) {
    int fd = fileno_of(f);
    int want = (int)(sz * n);
    int r = read(fd, p, want);
    if (r < want) fd_eof(fd, 1);   // short read: hit EOF (or error, feof suffices here)
    return r < 0 ? 0 : (unsigned)r / (sz ? sz : 1);
}
unsigned fwrite(const void* p, unsigned sz, unsigned n, FILE* f) {
    int w = write(fileno_of(f), p, sz * n);
    return w < 0 ? 0 : (unsigned)w / (sz ? sz : 1);
}
int rewind(FILE* f) { return fseek(f, 0, SEEK_SET); }
int fseek(FILE* f, int off, int whence) {
    int fd = fileno_of(f);
    if (lseek(fd, off, whence) < 0) return -1;
    fd_eof(fd, 0);
    return 0;
}
// Per-fd single-char pushback for ungetc (fd-indexed, zero-init = empty).
static int  unget_val[16];
static char unget_has[16];
int feof(FILE* f) { int fd = fileno_of(f); return (fd >= 0 && fd < 16) ? eof_flag[fd] : 0; }
int ferror(FILE* f) { (void)f; return 0; }
void clearerr(FILE* f) { fd_eof(fileno_of(f), 0); }
int fgetc(FILE* f) {
    int fd = fileno_of(f);
    if (fd >= 0 && fd < 16 && unget_has[fd]) { unget_has[fd] = 0; fd_eof(fd, 0); return unget_val[fd]; }
    char c;
    if (read(fd, &c, 1) == 1) return (unsigned char)c;
    fd_eof(fd, 1);
    return -1;
}
int getc(FILE* f) { return fgetc(f); }
int strcoll(const char* a, const char* b) { return strcmp(a, b); }  // "C" locale
int setvbuf(FILE* f, char* buf, int mode, unsigned size) {
    (void)f; (void)buf; (void)mode; (void)size; return 0;  // unbuffered
}
FILE* tmpfile(void) { return 0; }
char* tmpnam(char* s) {
    // Fake unique name under /APPDATA — sequential counter suffices here.
    static char buf[L_tmpnam];
    static unsigned seq;
    char* d = s ? s : buf;
    sprintf(d, "/APPDATA/TMP%08X", ++seq);
    return d;
}
int ungetc(int c, FILE* f) {
    int fd = fileno_of(f);
    if (fd < 0 || fd >= 16 || unget_has[fd]) return -1;
    unget_has[fd] = 1; unget_val[fd] = c & 0xFF;
    fd_eof(fd, 0);
    return c;
}
FILE* freopen(const char* path, const char* mode, FILE* f) {
    close(fileno_of(f));
    return fopen(path, mode);
}
int fputc(int c, FILE* f) { char b = (char)c; return write(fileno_of(f), &b, 1) == 1 ? c : -1; }
int pipe(int fds[2]) { return chk((int)__syscall1(SYS_PIPE, (uint32_t)fds)); }

// ---- string scanning (string.h family) ----
unsigned strspn(const char* s, const char* accept) {
    unsigned n = 0;
    while (s[n] && strchr(accept, s[n])) n++;
    return n;
}
unsigned strcspn(const char* s, const char* reject) {
    unsigned n = 0;
    while (s[n] && !strchr(reject, s[n])) n++;
    return n;
}
char* strpbrk(const char* s, const char* accept) {
    while (*s && !strchr(accept, *s)) s++;
    return *s ? (char*)s : 0;
}
char* strtok(char* s, const char* delim) {
    static char* save;
    if (s) save = s;
    if (!save) return 0;
    save += strspn(save, delim);
    if (!*save) { save = 0; return 0; }
    char* tok = save;
    save += strcspn(save, delim);
    if (*save) *save++ = 0; else save = 0;
    return tok;
}
void qsort(void* base, unsigned nmemb, unsigned size,
           int (*cmp)(const void*, const void*)) {
    // Insertion sort — fine for the small arrays apps sort here.
    char* b = (char*)base;
    char tmp[128];
    if (size > sizeof(tmp) || !cmp || !base) return;
    for (unsigned i = 1; i < nmemb; i++) {
        memcpy(tmp, b + i * size, size);
        unsigned j = i;
        while (j > 0 && cmp(b + (j - 1) * size, tmp) > 0) {
            memcpy(b + j * size, b + (j - 1) * size, size);
            j--;
        }
        memcpy(b + j * size, tmp, size);
    }
}
int dup2(int oldfd, int newfd) {
    return chk((int)__syscall3(SYS_DUP2, (uint32_t)oldfd, (uint32_t)newfd, 0));
}
int dup(int oldfd) {
    return chk((int)__syscall3(SYS_DUP2, (uint32_t)oldfd, 0xFFFFFFFFu, 0));
}

// ---- directories ----
typedef struct DIR_ {
    int fd;
    int len, pos;
    long count;              // entries returned so far (telldir/seekdir)
    char buf[256];
    struct dirent cur;
} DIR;

DIR* opendir(const char* path) {
    int fd = open(path, 0 /*O_RDONLY*/);
    if (fd < 0) return 0;
    DIR* d = malloc(sizeof(DIR));
    if (!d) { close(fd); return 0; }
    d->fd = fd; d->len = d->pos = 0; d->count = 0;
    return d;
}
int closedir(DIR* d) { int r = close(d->fd); free(d); return r; }
// fd->offset on a directory fd is the next child index, so lseek(0)
// rewinds enumeration. seekdir/telldir count entries (stable order).
void rewinddir(DIR* d) {
    lseek(d->fd, 0, SEEK_SET);
    d->len = d->pos = 0; d->count = 0;
}
long telldir(DIR* d) { return d->count; }
void seekdir(DIR* d, long pos) {
    if (pos == d->count) return;
    rewinddir(d);
    while (d->count < pos && readdir(d)) ;
}
struct dirent* readdir(DIR* d) {
    for (;;) {
        if (d->pos < d->len) {
            uint8_t* r = (uint8_t*)d->buf + d->pos;
            uint16_t reclen = *(uint16_t*)(r + 4);
            d->cur.d_ino = *(uint32_t*)r;
            d->cur.d_type = r[6];
            unsigned i = 0;
            for (; i < 63 && r[7 + i]; i++) d->cur.d_name[i] = (char)r[7 + i];
            d->cur.d_name[i] = 0;
            d->pos += reclen;
            d->count++;
            return &d->cur;
        }
        int n = (int)__syscall3(SYS_GETDENTS, (uint32_t)d->fd,
                                (uint32_t)d->buf, sizeof(d->buf));
        if (n <= 0) return 0;   // EOF or error
        d->len = n; d->pos = 0;
    }
}

// ---------------- fs metadata ----------------
#include "sys/stat.h"
#include "glob.h"
#include "pwd.h"
static void stat_zero_ext(struct stat* st) {
    st->st_dev = 0; st->st_nlink = 1; st->st_uid = 0; st->st_gid = 0;
    st->st_atime = 0; st->st_rdev = 0; st->st_blksize = 0; st->st_blocks = 0;
}
int stat(const char* path, struct stat* st) {
    stat_zero_ext(st);
    return chk((int)__syscall3(SYS_STAT, (uint32_t)path, (uint32_t)st, 0));
}
int fstat(int fd, struct stat* st) {
    stat_zero_ext(st);
    return chk((int)__syscall3(SYS_FSTAT, (uint32_t)fd, (uint32_t)st, 0));
}
int unlink(const char* path) { return chk((int)__syscall1(SYS_UNLINK, (uint32_t)path)); }
int mkdir(const char* path, unsigned mode) {
    (void)mode;
    return chk((int)__syscall1(SYS_MKDIR, (uint32_t)path));
}
char* getcwd(char* buf, unsigned size) {
    // POSIX/glibc: buf NULL means malloc the return buffer (size is a hint,
    // and 0 means "big enough"). bash's xgetcwd depends on this — without it
    // every interactive launch prints the shell-init getcwd error.
    if (!buf) {
        if (size < 256) size = 1024;
        buf = (char*)malloc(size);
        if (!buf) return 0;
        int r = chk((int)__syscall3(SYS_GETCWD, (uint32_t)buf, size, 0));
        if (r < 0) { free(buf); return 0; }
        return buf;
    }
    int r = chk((int)__syscall3(SYS_GETCWD, (uint32_t)buf, size, 0));
    return r < 0 ? 0 : buf;
}
int chdir(const char* path) { return chk((int)__syscall1(SYS_CHDIR, (uint32_t)path)); }

// ---------------- time / process ----------------
clock_t times(struct tms* t) {
    return (uint32_t)__syscall1(SYS_TIMES, (uint32_t)t);
}
int gettimeofday(struct timeval* tv, void* tz) {
    (void)tz;
    return (int)__syscall3(SYS_GETTIMEOFDAY, (uint32_t)tv, 0, 0);
}
time_t time(time_t* t) {
    struct timeval tv;
    gettimeofday(&tv, 0);
    if (t) *t = tv.tv_sec;
    return tv.tv_sec;
}

// ---------------- calendar time (UTC; no TZ database) ----------------
static const int mdays[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
static int is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0); }

struct tm* gmtime(const time_t* tp) {
    static struct tm t;
    uint32_t days = *tp / 86400, rem = *tp % 86400;
    t.tm_hour = rem / 3600; rem %= 3600;
    t.tm_min = rem / 60; t.tm_sec = rem % 60;
    t.tm_wday = (days + 4) % 7;              // 1970-01-01 was Thursday
    int y = 1970;
    for (;;) {
        int dy = is_leap(y) ? 366 : 365;
        if (days < (uint32_t)dy) break;
        days -= dy; y++;
    }
    t.tm_year = y - 1900;
    t.tm_yday = days;
    int m = 0;
    while (m < 12) {
        int dm = mdays[m] + (m == 1 && is_leap(y));
        if (days < (uint32_t)dm) break;
        days -= dm; m++;
    }
    t.tm_mon = m;
    t.tm_mday = days + 1;
    t.tm_isdst = 0;
    t.tm_gmtoff = 0;
    return &t;
}
struct tm* localtime(const time_t* tp) { return gmtime(tp); }  // no TZ support
struct tm* gmtime_r(const time_t* tp, struct tm* r) { struct tm* t = gmtime(tp); if (r) *r = *t; return r; }
struct tm* localtime_r(const time_t* tp, struct tm* r) { return gmtime_r(tp, r); }
double difftime(time_t t1, time_t t0) { return (double)((long)t1 - (long)t0); }
time_t mktime(struct tm* t) {
    uint32_t days = 0;
    for (int y = 1970; y < t->tm_year + 1900; y++) days += is_leap(y) ? 366 : 365;
    for (int m = 0; m < t->tm_mon; m++) days += mdays[m] + (m == 1 && is_leap(t->tm_year + 1900));
    days += t->tm_mday - 1;
    return days * 86400 + t->tm_hour * 3600 + t->tm_min * 60 + t->tm_sec;
}
size_t strftime(char* s, size_t max, const char* fmt, const struct tm* t) {
    static const char* wdn[] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
    static const char* mon[] = {"Jan","Feb","Mar","Apr","May","Jun",
                                "Jul","Aug","Sep","Oct","Nov","Dec"};
    uint32_t n = 0;
    char tmp[16];
    for (; *fmt && n + 1 < max; fmt++) {
        const char* p = 0;
        if (*fmt != '%') { s[n++] = *fmt; continue; }
        fmt++;
        switch (*fmt) {
        case 'Y': snprintf(tmp, 16, "%u", t->tm_year + 1900); p = tmp; break;
        case 'm': snprintf(tmp, 16, "%02d", t->tm_mon + 1);   p = tmp; break;
        case 'd': snprintf(tmp, 16, "%02d", t->tm_mday);      p = tmp; break;
        case 'H': snprintf(tmp, 16, "%02d", t->tm_hour);      p = tmp; break;
        case 'M': snprintf(tmp, 16, "%02d", t->tm_min);       p = tmp; break;
        case 'S': snprintf(tmp, 16, "%02d", t->tm_sec);       p = tmp; break;
        case 'a': p = wdn[t->tm_wday % 7]; break;
        case 'b': p = mon[t->tm_mon % 12]; break;
        case 'j': snprintf(tmp, 16, "%03d", t->tm_yday + 1);  p = tmp; break;
        case '%': s[n++] = '%'; break;
        default:  s[n++] = '%'; s[n++] = *fmt; break;
        }
        if (p) while (*p && n + 1 < max) s[n++] = *p++;
    }
    s[n] = 0;
    return n;
}
char* asctime(const struct tm* t) {
    static char buf[32];
    static const char* wdn[] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
    static const char* mon[] = {"Jan","Feb","Mar","Apr","May","Jun",
                                "Jul","Aug","Sep","Oct","Nov","Dec"};
    snprintf(buf, sizeof(buf), "%.3s %.3s %2d %.2d:%.2d:%.2d %d\n",
             wdn[t->tm_wday % 7], mon[t->tm_mon % 12], t->tm_mday,
             t->tm_hour, t->tm_min, t->tm_sec, t->tm_year + 1900);
    return buf;
}
char* ctime(const time_t* t) { return asctime(localtime(t)); }
int kill(int pid, int sig) {
    return (int)__syscall3(SYS_KILL, (uint32_t)pid, (uint32_t)sig, 0);
}

// ---------------- signals ----------------
int sigaction(int sig, sighandler_t handler, sighandler_t* old) {
    sighandler_t o = SIG_DFL;
    int r = (int)__syscall3(SYS_SIGACTION, (uint32_t)sig,
                          (uint32_t)handler, (uint32_t)&o);
    if (r < 0) { errno = -r; return -1; }
    if (old) *old = o;
    return 0;
}
int raise(int sig) { return kill(getpid(), sig); }
int sigprocmask(int how, const sigset_t* set, sigset_t* old) {
    int r = (int)__syscall3(SYS_SIGPROCMASK, (uint32_t)how,
                            (uint32_t)set, (uint32_t)old);
    if (r < 0) { errno = -r; return -1; }
    return 0;
}
unsigned alarm(unsigned sec) {
    __syscall1(SYS_ALARM, (uint32_t)sec);
    return 0;
}
int pause(void) {
    int r = (int)__syscall0(SYS_PAUSE);
    errno = -r;   // pause always returns -1 with EINTR
    return -1;
}

int fork(void)  { return (int)__syscall1(SYS_FORK, 0); }

int putc(int c, FILE* f) { return fputc(c, f); }

// ---------------- pthreads (clone-style: shared address space) ----------------
typedef unsigned pthread_t;
typedef struct { void* stack; unsigned stack_size; } pthread_attr_t;
void* malloc(unsigned);

int pthread_create(pthread_t* t, const pthread_attr_t* attr,
                   void* (*start)(void*), void* arg) {
    unsigned ssz = (attr && attr->stack_size) ? attr->stack_size : 65536u;
    void* stk = (attr && attr->stack) ? attr->stack : malloc(ssz);
    if (!stk) { errno = 12; return -1; }                 // ENOMEM
    unsigned top = ((unsigned)stk + ssz) & ~15u;
    int tid = (int)__syscall3(SYS_THREAD_CREATE, (unsigned)start,
                              (unsigned)arg, top);
    if (tid < 0) { errno = -tid; return -1; }
    if (t) *t = (pthread_t)tid;
    return 0;
}
int pthread_join(pthread_t t, void** retval) {
    // Wait polls the zombie table: -11 EAGAIN while the thread runs.
    for (;;) {
        int r = (int)__syscall1(SYS_WAIT, t);
        if (r != -11) {
            if (retval) *retval = (void*)(unsigned)r;
            return (r < 0) ? -1 : 0;
        }
        usleep(10000);
    }
}
void pthread_exit(void* retval) {
    __syscall1(SYS_PROCESS_EXIT, (unsigned)retval);
    for (;;) {}
}
// execve: real image-replacing exec (kernel SYS_EXECVE). Never returns on
// success; returns -1 with errno on failure.
int execve(const char* p, char** a, char** e) {
    int r = (int)__syscall3(SYS_EXECVE, (uint32_t)p, (uint32_t)a, (uint32_t)e);
    if (r < 0) { errno = -r; return -1; }
    return r;
}
int wait(int* st) { (void)st; return (int)__syscall1(SYS_WAIT, 0); }
// Timer runs at ~18.2Hz (BIOS PIT default — no reprogramming in kernel).
unsigned sleep(unsigned sec) {
    __syscall1(SYS_PROCESS_SLEEP, sec * 18u);
    return 0;
}
int usleep(unsigned usec) {
    unsigned ticks = (usec * 18u) / 1000000u;
    __syscall1(SYS_PROCESS_SLEEP, ticks ? ticks : 1u);
    return 0;
}

// ---------------- libc expansion ----------------
// ctype
int isdigit(int c)  { return c >= '0' && c <= '9'; }
int isalpha(int c)  { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
int isalnum(int c)  { return isalpha(c) || isdigit(c); }
int isspace(int c)  { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }
int isupper(int c)  { return c >= 'A' && c <= 'Z'; }
int islower(int c)  { return c >= 'a' && c <= 'z'; }
int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int ispunct(int c)  { return c > ' ' && c < 0x7f && !isalnum(c); }
int toupper(int c)  { return islower(c) ? c - 32 : c; }
int tolower(int c)  { return isupper(c) ? c + 32 : c; }

// more string
char* strchr(const char* s, int c) {
    for (; *s; s++) if (*s == (char)c) return (char*)s;
    return c ? 0 : (char*)s;
}
char* strrchr(const char* s, int c) {
    char* last = 0;
    for (; *s; s++) if (*s == (char)c) last = (char*)s;
    return last;
}
char* strstr(const char* h, const char* n) {
    if (!*n) return (char*)h;
    unsigned nl = (unsigned)strlen(n);
    for (; *h; h++)
        if (strncmp(h, n, nl) == 0) return (char*)h;
    return 0;
}
char* strcat(char* d, const char* s) {
    char* p = d + strlen(d);
    while ((*p++ = *s++)) ;
    return d;
}
char* strncat(char* d, const char* s, unsigned n) {
    char* p = d + strlen(d);
    unsigned i = 0;
    for (; i < n && s[i]; i++) p[i] = s[i];
    p[i] = 0;
    return d;
}
char* strdup(const char* s) {
    unsigned n = (unsigned)strlen(s) + 1;
    char* d = malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}
void* memmove(void* d, const void* s, unsigned n) {
    char* dd = (char*)d; const char* ss = (const char*)s;
    if (dd < ss) { for (unsigned i = 0; i < n; i++) dd[i] = ss[i]; }
    else for (unsigned i = n; i-- > 0;) dd[i] = ss[i];
    return d;
}
int memcmp(const void* a, const void* b, unsigned n) {
    const unsigned char* x = (const unsigned char*)a, *y = (const unsigned char*)b;
    for (unsigned i = 0; i < n; i++) if (x[i] != y[i]) return x[i] - y[i];
    return 0;
}
void* memchr(const void* s, int c, unsigned n) {
    const unsigned char* p = (const unsigned char*)s;
    for (unsigned i = 0; i < n; i++) if (p[i] == (unsigned char)c) return (void*)(p + i);
    return 0;
}

// more stdlib
int abs(int x)  { return x < 0 ? -x : x; }
long labs(long x) { return x < 0 ? -x : x; }
long long llabs(long long x) { return x < 0 ? -x : x; }
void* calloc(unsigned n, unsigned sz) {
    unsigned t = n * sz;
    void* p = malloc(t);
    if (p) memset(p, 0, t);
    return p;
}
void* realloc(void* p, unsigned n) {
    if (!p) return malloc(n);
    // conservative: allocate new, copy old block size (untracked → copy n)
    blk_t* b = (blk_t*)p - 1;
    if (b->size >= n) return p;
    void* np = malloc(n);
    if (!np) return 0;
    memcpy(np, p, b->size);
    free(p);
    return np;
}
long strtol(const char* s, char** end, int base) {
    while (isspace(*s)) s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    if (base == 0) base = (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) ? 16 : 10;
    if (base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    long v = 0; int any = 0;
    for (; *s; s++) {
        int d = isdigit(*s) ? *s - '0'
              : *s >= 'a' ? *s - 'a' + 10
              : *s >= 'A' ? *s - 'A' + 10 : -1;
        if (d < 0 || d >= base) break;
        v = v * base + d; any = 1;
    }
    if (end) *end = (char*)s;
    if (!any) return 0;
    return neg ? -v : v;
}
unsigned long strtoul(const char* s, char** end, int base) {
    return (unsigned long)strtol(s, end, base);
}
double strtod(const char* s, char** end) {
    while (isspace(*s)) s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    double v = 0; int any = 0;
    while (isdigit(*s)) { v = v * 10 + (*s - '0'); s++; any = 1; }
    if (*s == '.') {
        s++;
        double f = 0, sc = 1;
        while (isdigit(*s)) { f = f * 10 + (*s - '0'); sc *= 10; s++; any = 1; }
        v += f / sc;
    }
    if (*s == 'e' || *s == 'E') {
        s++;
        int eneg = 0;
        if (*s == '-') { eneg = 1; s++; } else if (*s == '+') s++;
        int e = 0;
        while (isdigit(*s)) { e = e * 10 + (*s - '0'); s++; }
        double m = 1;
        for (int i = 0; i < e; i++) m *= eneg ? 0.1 : 10.0;
        v *= m;
    }
    if (end) *end = (char*)s;
    if (!any) return 0;
    return neg ? -v : v;
}
float strtof(const char* s, char** end) { return (float)strtod(s, end); }
double atof(const char* s) { return strtod(s, 0); }
char* getenv(const char* name) {
    if (!environ || !name) return 0;
    int n = strlen(name);
    for (char** e = environ; *e; e++)
        if (strncmp(*e, name, n) == 0 && (*e)[n] == '=')
            return *e + n + 1;
    return 0;
}
const char* strerror(int e) {
    switch (e) {
    case 0:  return "success";
    case 2:  return "no such file or directory";
    case 3:  return "no such process";
    case 9:  return "bad file descriptor";
    case 11: return "try again";
    case 12: return "out of memory";
    case 17: return "file exists";
    case 20: return "not a directory";
    case 21: return "is a directory";
    case 22: return "invalid argument";
    case 24: return "too many open files";
    case 32: return "broken pipe";
    case 34: return "result too large";
    case 38: return "function not implemented";
    default: return "unknown error";
    }
}

// more stdio
int vfprintf(FILE* f, const char* fmt, void* ap) {
    char buf[1024];
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    if (n > 0) fputs(buf, f);
    return n;
}

int fprintf(FILE* f, const char* fmt, ...) {
    char buf[512];
    int n = vsnprintf(buf, sizeof(buf), fmt, (void*)(&fmt + 1));
    if (n <= 0) return n;
    write(fileno_of(f), buf, (unsigned)n);
    return n;
}
int getchar(void) { char c; return read(0, &c, 1) == 1 ? (unsigned char)c : -1; }
// fgets(buf, n, stream) — canonical POSIX form.
char* fgets(char* buf, int n, FILE* f) {
    int i = 0;
    while (i < n - 1) {
        int c = fgetc(f);
        if (c < 0) break;
        buf[i++] = (char)c;
        if (c == '\n') break;
    }
    buf[i] = 0;
    return (i || !feof(f)) ? buf : 0;
}
int sbrk(int incr) { return (int)__syscall1(SYS_SBRK, (uint32_t)incr); }
int getpid(void)   { return (int)__syscall0(SYS_GETPID); }
void exit(int rc)  { __syscall1(SYS_PROCESS_EXIT, (uint32_t)rc); for (;;) {} }

int putchar(int c) { char b = (char)c; write(1, &b, 1); return c; }
int puts(const char* s) { write(1, s, strlen(s)); return putchar('\n'); }
int fputs(const char* s, FILE* f) { return write(fileno_of(f), s, strlen(s)); }

// ---------------- malloc (sbrk-backed first-fit) ----------------
static blk_t* heap_head;

void* malloc(unsigned n) {
    if (!n) return 0;
    n = (n + 7u) & ~7u;
    for (blk_t* b = heap_head; b; b = b->next) {
        if (b->free && b->size >= n) {
            if (b->size >= n + sizeof(blk_t) + 8) {
                blk_t* nb = (blk_t*)((uint8_t*)(b + 1) + n);
                nb->size = b->size - n - sizeof(blk_t);
                nb->free = 1;
                nb->next = b->next;
                b->next = nb;
                b->size = n;
            }
            b->free = 0;
            return b + 1;
        }
    }
    uint32_t want = n + sizeof(blk_t);
    if (want < 8192) want = 8192;
    int old = sbrk((int)want);
    if (old < 0) return 0;
    blk_t* b = (blk_t*)old;
    b->size = want - sizeof(blk_t);
    b->free = 1;
    b->next = 0;
    if (!heap_head) heap_head = b;
    else { blk_t* t = heap_head; while (t->next) t = t->next; t->next = b; }
    return malloc(n);
}
void free(void* p) {
    if (!p) return;
    blk_t* b = (blk_t*)p - 1;
    b->free = 1;
    if (b->next && b->next->free) {
        b->size += sizeof(blk_t) + b->next->size;
        b->next = b->next->next;
    }
}

// ---------------- printf-lite ----------------
// Supports %d %u %x %s %c %% — no floats yet.

uint64_t __udivmoddi4(uint64_t n, uint64_t d, uint64_t* r) {
    uint64_t q = 0, rem = 0;
    for (int i = 63; i >= 0; i--) {
        rem = (rem << 1) | ((n >> i) & 1);
        if (rem >= d) { rem -= d; q |= (1ULL << i); }
    }
    if (r) *r = rem;
    return q;
}
int64_t __divmoddi4(int64_t n, int64_t d, int64_t* r) {
    int ns = n < 0, ds = d < 0;
    uint64_t un = ns ? -(uint64_t)n : (uint64_t)n;
    uint64_t ud = ds ? -(uint64_t)d : (uint64_t)d;
    uint64_t ur;
    uint64_t uq = __udivmoddi4(un, ud, &ur);
    if (ns ^ ds) uq = (uint64_t)-(int64_t)uq;
    if (ns) ur = (uint64_t)-(int64_t)ur;
    if (r) *r = (int64_t)ur;
    return (int64_t)uq;
}
static void emit_f64(double v, char** w) {
    if (v != v) { (*w)[0]='n';(*w)[1]='a';(*w)[2]='n';*w+=3; return; }
    if (v < 0) { *(*w)++ = '-'; v = -v; }
    char ibuf[20]; int in = 0;
    double ip = v;
    if (ip < 1.0) ibuf[in++] = '0';
    else {
        double scale = 1.0;
        while (ip / scale >= 10.0) scale *= 10.0;
        while (scale >= 1.0) {
            int d = (int)(ip / scale);
            ibuf[in++] = '0' + (d % 10);
            ip -= d * scale;
            scale /= 10.0;
        }
    }
    for (int i = 0; i < in; i++) *(*w)++ = ibuf[i];
    double frac = v - (double)(int64_t)v;
    char fbuf[4];
    int last = 0;
    for (int i = 0; i < 3; i++) {
        frac *= 10.0;
        fbuf[i] = '0' + (int)(frac) % 10;
        frac -= (double)(int)frac;
        if (fbuf[i] != '0') last = i + 1;
    }
    if (last) {
        *(*w)++ = '.';
        for (int i = 0; i < last; i++) *(*w)++ = fbuf[i];
    }
}

int vsnprintf(char* buf, unsigned size, const char* fmt, void* ap_) {
    uint32_t* ap = (uint32_t*)ap_;
    char* w = buf;
    char* end = buf + size - 1;
    for (const char* f = fmt; *f && w < end; f++) {
        if (*f != '%') { *w++ = *f; continue; }
        f++;
        int zpad = 0, width = 0;
        if (*f == '0') { zpad = 1; f++; }
        while (*f >= '0' && *f <= '9') { width = width * 10 + (*f - '0'); f++; }
        int is_ll = 0;
        if (*f == 'l') { f++; if (*f == 'l') { is_ll = 1; f++; } }
        switch (*f) {
        case 'd': case 'i': {
            if (is_ll) {
                int64_t v = *(int64_t*)ap; ap += 2;
                char tmp[24]; int n = 0;
                if (v < 0) { *w++ = '-'; v = -v; }
                if (!v) tmp[n++] = '0';
                while (v) { tmp[n++] = '0' + (int)(v % 10); v /= 10; }
                while (n < width) tmp[n++] = zpad ? '0' : ' ';
                while (n && w < end) *w++ = tmp[--n];
            } else {
                int32_t v = (int32_t)*ap++;
                char tmp[16]; int n = 0;
                if (v < 0) { *w++ = '-'; v = -v; }
                uint32_t uv = (uint32_t)v;
                if (!uv) tmp[n++] = '0';
                while (uv) { tmp[n++] = '0' + (int)(uv % 10); uv /= 10; }
                while (n < width) tmp[n++] = zpad ? '0' : ' ';
                while (n && w < end) *w++ = tmp[--n];
            }
            break;
        }
        case 'u': case 'x': {
            uint32_t v = *ap++;
            char tmp[16]; int n = 0;
            unsigned base = (*f == 'x') ? 16 : 10;
            const char* hex = "0123456789abcdef";
            if (!v) tmp[n++] = '0';
            while (v) { tmp[n++] = hex[v % base]; v /= base; }
            while (n < width) tmp[n++] = zpad ? '0' : ' ';
            while (n && w < end) *w++ = tmp[--n];
            break;
        }
        case 'f': case 'g': case 'F': case 'G': {
            double v = *(double*)ap; ap += 2;
            emit_f64(v, &w);
            break;
        }
        case 's': { const char* s = (const char*)*ap++;
                    while (*s && w < end) *w++ = *s++; } break;
        case 'S': { const unsigned short* s = (const unsigned short*)*ap++;
                    while (*s && w < end) *w++ = (char)(*s < 0x80 ? *s : '?'), s++; } break;
        case 'c': case 'C': *w++ = (char)*ap++; break;
        case '%': *w++ = '%'; break;
        case 0: goto done;
        default: *w++ = '?'; ap++; break;
        }
    }
done:
    *w = 0;
    return (int)(w - buf);
}

int snprintf(char* buf, unsigned size, const char* fmt, ...) {
    void* ap = (void*)(&fmt + 1);
    return vsnprintf(buf, size, fmt, ap);
}

int printf(const char* fmt, ...) {
    char buf[512];
    void* ap = (void*)(&fmt + 1);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    write(1, buf, (unsigned)n);
    return n;
}

int sprintf(char* buf, const char* fmt, ...) {
    void* ap = (void*)(&fmt + 1);
    return vsnprintf(buf, 0x100000, fmt, ap);
}

// vsscanf subset — integer/float/string conversions Duktape needs
// (%d %i %u %x %o %c %s %f family %n, l/ll/h modifiers, %%, field widths).
static const char* skip_ws(const char* s) {
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' || *s == '\v' || *s == '\f') s++;
    return s;
}
static int digit_of(char c, int base) {
    int v = (c >= '0' && c <= '9') ? c - '0'
          : (c >= 'a' && c <= 'f') ? c - 'a' + 10
          : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
    return (v >= 0 && v < base) ? v : -1;
}
int vsscanf(const char* s, const char* fmt, void* ap_) {
    uint32_t* ap = (uint32_t*)ap_;
    const char* s_start = s;
    int converted = 0;
    while (*fmt) {
        if (*fmt == ' ' || *fmt == '\t' || *fmt == '\n') {
            s = skip_ws(s); fmt++; continue;
        }
        if (*fmt != '%') {
            if (*s != *fmt) return converted;
            s++; fmt++; continue;
        }
        fmt++;
        if (*fmt == '%') { if (*s != '%') return converted; s++; fmt++; continue; }
        int suppress = 0;
        if (*fmt == '*') { suppress = 1; fmt++; }
        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        int len = 0;   // 0=default, 'h', 'l', 2='ll'
        if (*fmt == 'h') { len = 'h'; fmt++; }
        else if (*fmt == 'l') {
            len = 'l'; fmt++;
            if (*fmt == 'l') { len = 2; fmt++; }
        }
        char c = *fmt++;
        if (c == 'n') {
            if (!suppress) *(int*)*ap++ = (int)(s - s_start);
            continue;
        }
        if (c == 'c') {
            if (!*s) return converted;
            if (!suppress) { *(char*)*ap++ = *s; converted++; }
            s++; continue;
        }
        if (c == 's') {
            s = skip_ws(s);
            const char* start = s;
            char* out = suppress ? 0 : (char*)*ap++;
            int n = 0;
            while (*s && *s != ' ' && *s != '\t' && *s != '\n' && *s != '\r' &&
                   (!width || n < width)) {
                if (out) out[n] = *s;
                s++; n++;
            }
            if (s == start) return converted;
            if (out) { out[n] = 0; converted++; }
            continue;
        }
        if (c == 'f' || c == 'e' || c == 'g' || c == 'F' || c == 'E' || c == 'G') {
            s = skip_ws(s);
            char* endp = 0;
            double v = strtod(s, &endp);
            if (endp == s) return converted;
            s = endp;
            if (!suppress) {
                if (len == 0) { *(float*)*ap++ = (float)v; }
                else { *(double*)*ap = v; ap += 2; }
                converted++;
            }
            continue;
        }
        int base = 10;
        if (c == 'x' || c == 'X' || c == 'p') base = 16;
        else if (c == 'o') base = 8;
        else if (c == 'i') base = 0;
        else if (c != 'd' && c != 'u') return converted;   // unknown specifier
        s = skip_ws(s);
        int neg = 0;
        if (*s == '-' || *s == '+') { neg = (*s == '-'); s++; }
        if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
            s += 2; if (base == 0) base = 16;
        }
        if (base == 0) base = (*s == '0') ? 8 : 10;
        unsigned long long v = 0;
        int nd = 0;
        while (*s && digit_of(*s, base) >= 0 && (!width || nd < width)) {
            v = v * base + (unsigned)digit_of(*s, base);
            s++; nd++;
        }
        if (!nd) return converted;
        if (neg) v = (unsigned long long)-(long long)v;
        if (!suppress) {
            if (len == 2) { *(long long*)*ap = (long long)v; ap += 2; }
            else if (len == 'l') { *(long*)*ap++ = (long)v; }
            else { *(int*)*ap++ = (int)v; }
            converted++;
        }
    }
    return converted;
}
int sscanf(const char* s, const char* fmt, ...) {
    void* ap = (void*)(&fmt + 1);
    return vsscanf(s, fmt, ap);
}

// ---------------- batch additions (libshared link deps) ----------------
static unsigned env_cap = 0;   // heap environ capacity; 0 = still using stack envp[]
int setenv(const char* name, const char* value, int overwrite) {
    if (!environ || !name || !value) return -1;
    int n = strlen(name);
    for (char** e = environ; *e; e++)
        if (strncmp(*e, name, n) == 0 && (*e)[n] == '=') {
            if (!overwrite) return 0;
            int vn = strlen(value);
            *e = (char*)malloc(n + vn + 2);
            memcpy(*e, name, n); (*e)[n] = '='; strcpy(*e + n + 1, value);
            return 0;
        }
    // Append: the original envp[] lives inside the process stack layout —
    // it has no room to grow. Migrate to a heap array once, then append.
    int cnt = 0;
    for (char** e = environ; *e; e++) cnt++;
    if (cnt + 2 > (int)env_cap) {
        unsigned ncap = env_cap ? env_cap * 2 : (unsigned)cnt + 16;
        char** ne = (char**)malloc(sizeof(char*) * ncap);
        if (!ne) return -1;
        for (int i = 0; i <= cnt; i++) ne[i] = environ[i];
        environ = ne;
        env_cap = ncap;
    }
    int vn = strlen(value);
    char* slot = (char*)malloc(n + vn + 2);
    if (!slot) return -1;
    memcpy(slot, name, n); slot[n] = '='; strcpy(slot + n + 1, value);
    environ[cnt] = slot;
    environ[cnt + 1] = 0;
    return 0;
}
int unsetenv(const char* name) {
    if (!environ || !name) return -1;
    int n = strlen(name);
    for (char** e = environ; *e; e++)
        if (strncmp(*e, name, n) == 0 && (*e)[n] == '=') {
            while (*e) { *e = *(e + 1); e++; }
            return 0;
        }
    return 0;
}
/* group db — single-user OS: everyone is in group 0 ("gemini"). */
#include "grp.h"
struct group* getgrnam(const char* name) {
    static struct group g = { (char*)"gemini", (char*)"x", 0, 0 };
    if (name && strcmp(name, "gemini") && strcmp(name, "root")) return 0;
    return &g;
}
struct group* getgrgid(int gid) {
    static struct group g = { (char*)"gemini", (char*)"x", 0, 0 };
    return gid == 0 ? &g : 0;
}
int getgroups(int size, int* list) {
    if (size > 0 && list) list[0] = 0;
    return 1;
}
int getppid(void) { return 1; }
int gethostname(char* name, size_t len) {
    const char* h = "gemini-os";
    size_t n = strlen(h) + 1;
    if (len < n) return -1;
    memcpy(name, h, n);
    return 0;
}
int getdtablesize(void) { return 256; }

int execle(const char* path, const char* arg0, ...) {
    char* argv[80];
    int n = 0;
    argv[n++] = (char*)arg0;
    va_list ap;
    va_start(ap, arg0);
    const char* a;
    while (n < 79 && (a = va_arg(ap, const char*)) != 0)
        argv[n++] = (char*)a;
    argv[n] = 0;
    char* ev[130];
    int m = 0;
    const char* e;
    while (m < 129 && (e = va_arg(ap, const char*)) != 0)
        ev[m++] = (char*)e;
    ev[m] = 0;
    va_end(ap);
    return execve(path, argv, m ? ev : environ);
}

int creat(const char* path, int mode) {
    return open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
}

/* nanosleep — no high-res sleep syscall; busy-wait via usleep ticks. */
int nanosleep(const struct timespec* req, struct timespec* rem) {
    if (rem) { rem->tv_sec = 0; rem->tv_nsec = 0; }
    if (!req) return -1;
    /* SYS_PROCESS_SLEEP granularity is ~10ms ticks; usleep handles sub-tick */
    unsigned long ms = (unsigned long)req->tv_sec * 1000 + req->tv_nsec / 1000000;
    unsigned long us = (unsigned long)req->tv_nsec % 1000000;
    if (ms) __syscall1(SYS_PROCESS_SLEEP, ms);
    if (us) usleep((unsigned)us);
    return 0;
}

/* mblen/mbrlen — single-byte charset; state arg ignored. */
int mblen(const char* s, size_t n) {
    if (!s) return 0;
    return (n && *s) ? 1 : 0;
}
size_t mbrlen(const char* s, size_t n, void* ps) {
    (void)ps;
    if (!s) return (size_t)-2;
    return (n && *s) ? 1 : 0;
}

int putenv(char* string) {
    if (!string) return -1;
    char* eq = strchr(string, '=');
    if (!eq) return unsetenv(string);
    char save = *eq;
    *eq = 0;
    int r = setenv(string, eq + 1, 1);
    *eq = save;
    return r;
}
long timezone = 0;
void tzset(void) {}
int64_t __moddi3(int64_t n, int64_t d) {
    int64_t r;
    __divmoddi4(n, d, &r);
    return r;
}
int64_t __divdi3(int64_t n, int64_t d) {
    int64_t r;
    return __divmoddi4(n, d, &r);
}
uint64_t __udivdi3(uint64_t n, uint64_t d) {
    uint64_t r;
    return __udivmoddi4(n, d, &r);
}
int isblank(int c) { return c == ' ' || c == '\t'; }
int iscntrl(int c) { return (c >= 0 && c < 32) || c == 0x7f; }
int isgraph(int c) { return c > ' ' && c < 0x7f; }
int isprint(int c) { return c >= ' ' && c < 0x7f; }
long atol(const char* s) { return (long)strtol(s, 0, 10); }
long long strtoll(const char* s, char** end, int base) { return (long long)strtol(s, end, base); }
unsigned long long strtoull(const char* s, char** end, int base) { return (unsigned long long)strtol(s, end, base); }
long long strtoimax(const char* s, char** end, int base) { return (long long)strtol(s, end, base); }
unsigned long long strtoumax(const char* s, char** end, int base) { return (unsigned long long)strtol(s, end, base); }
void abort(void) { raise(SIGABRT); exit(134); for (;;) {} }

// libgcc runtime helpers (freestanding link has no libgcc.a).
uint64_t __umoddi3(uint64_t n, uint64_t d) { uint64_t r; __udivmoddi4(n, d, &r); return r; }
int __popcountsi2(unsigned a) {
    int c = 0; while (a) { c += a & 1; a >>= 1; } return c;
}
int __popcountdi2(uint64_t a) {
    return __popcountsi2((unsigned)a) + __popcountsi2((unsigned)(a >> 32));
}
int __ctzdi2(uint64_t a) {
    if (!a) return 64;
    int c = 0; while (!(a & 1)) { c++; a >>= 1; } return c;
}
int __clzdi2(uint64_t a) {
    if (!a) return 64;
    int c = 0; while (!((int64_t)a < 0)) { c++; a <<= 1; } return c;
}
void __assert_fail(const char* expr, const char* file, int line) {
    printf("assert fail: %s (%s:%d)\n", expr, file, line);
    abort();
}
int fflush(FILE* f) { (void)f; return 0; }
int ftell(FILE* f) { if (!f) return -1; return lseek(fileno_of(f), 0, SEEK_CUR); }
int remove(const char* path) { return unlink(path); }
int rename(const char* a, const char* b) {
    return chk((int)__syscall2(SYS_RENAME, (uint32_t)a, (uint32_t)b));
}
int lstat(const char* path, struct stat* st) { return stat(path, st); }
int fchmod(int fd, mode_t m) { (void)fd; (void)m; return 0; }
int chmod(const char* p, unsigned m) { (void)p; (void)m; return 0; }
int truncate(const char* p, long l) { return (int)__syscall2(SYS_TRUNCATE, (uint32_t)p, (uint32_t)l); }
int ftruncate(int fd, long l) { return (int)__syscall2(SYS_FTRUNCATE, (uint32_t)fd, (uint32_t)l); }
int fsync(int fd) { (void)fd; return 0; }
int fdatasync(int fd) { (void)fd; return 0; }
int fileno(FILE* f) { return fileno_of(f); }   /* fixed: was raw pointer cast, breaking fileno(stdout)=1 etc */
char* realpath(const char* path, char* resolved) {
    if (!resolved) resolved = (char*)malloc(128);
    if (!resolved) return 0;
    strcpy(resolved, path);
    return resolved;
}
int glob(const char* pattern, int flags, int (*errfn)(const char*, int), glob_t* result) {
    (void)pattern; (void)flags; (void)errfn;
    if (result) { result->gl_pathc = 0; result->gl_pathv = 0; }
    return GLOB_NOMATCH;
}
void globfree(glob_t* result) { (void)result; }
struct passwd* getpwuid(int uid) {
    (void)uid;
    static struct passwd pw;
    static char n[] = "user", d[] = "/";
    pw.pw_name = n; pw.pw_dir = d; pw.pw_uid = 0; pw.pw_gid = 0;
    pw.pw_gecos = "root"; pw.pw_shell = "/APPS/BASH.ELF"; return &pw;
}
struct passwd* getpwnam(const char* name) { (void)name; return getpwuid(0); }
int strcasecmp(const char* a, const char* b) {
    while (*a && *b) {
        int d = tolower((unsigned char)*a) - tolower((unsigned char)*b);
        if (d) return d;
        a++; b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}
int strncasecmp(const char* a, const char* b, unsigned n) {
    for (unsigned i = 0; i < n; i++) {
        int d = tolower((unsigned char)a[i]) - tolower((unsigned char)b[i]);
        if (d || !a[i]) return d;
    }
    return 0;
}
double round(double v) { return v < 0 ? (double)(int64_t)(v - 0.5) : (double)(int64_t)(v + 0.5); }
long lrint(double v) { return (long)round(v); }
long long llrint(double v) { return (long long)round(v); }
float roundf(float v) { return (float)round(v); }
double fabs(double v) { return v < 0 ? -v : v; }
double floor(double v) { int64_t i = (int64_t)v; return (double)i - (v < i ? 1 : 0); }
double ceil(double v) { int64_t i = (int64_t)v; return (double)i + (v > i ? 1 : 0); }
double fmod(double a, double b) { return b == 0 ? 0 : a - (int64_t)(a / b) * b; }
void (*signal(int sig, void (*fn)(int)))(int) {
    sighandler_t old = SIG_ERR;
    int r = (int)__syscall3(SYS_SIGACTION, (uint32_t)sig,
                          (uint32_t)fn, (uint32_t)&old);
    if (r < 0) { errno = -r; return SIG_ERR; }
    return old;
}
int spawn(const char* path, const char* args);
int waitpid(int pid, int* status, int options);

// Resolve a program name like system() does: as-given, /APPS/<prog>,
// /APPS/<prog>.ELF, then /APPS/<PROG>.ELF (files are stored uppercase).
// Returns child pid or -1.
static int spawn_resolved(const char* prog, const char* args) {
    int pid = spawn(prog, args);
    if (pid >= 0) return pid;
    char cand[96];
    snprintf(cand, sizeof(cand), "/APPS/%s", prog);
    pid = spawn(cand, args);
    if (pid >= 0) return pid;
    snprintf(cand, sizeof(cand), "/APPS/%s.ELF", prog);
    pid = spawn(cand, args);
    if (pid >= 0) return pid;
    char up[48];
    unsigned j = 0;
    for (; prog[j] && j < sizeof(up) - 5; j++)
        up[j] = (prog[j] >= 'a' && prog[j] <= 'z') ? prog[j] - 32 : prog[j];
    up[j] = 0;
    snprintf(cand, sizeof(cand), "/APPS/%s.ELF", up);
    return spawn(cand, args);
}

// execvp: posix PATH search then execve. Never returns on success.
// The kernel resolves extensionless leaves to .ELF, so PATH candidates
// need no suffix handling here.
int execvp(const char* path, char* const argv[]) {
    if (!path || !argv) { errno = 14; return -1; }
    extern char** environ;
    if (strchr(path, '/')) return execve(path, (char**)argv, environ);
    const char* pe = getenv("PATH");
    if (!pe) pe = "/APPS";
    char cand[160];
    int enoent = 0;
    while (*pe) {
        unsigned n = 0;
        while (*pe && *pe != ':' && n < sizeof(cand) - 2) cand[n++] = *pe++;
        if (*pe == ':') pe++;
        if (!n) continue;
        cand[n] = 0;
        unsigned tl = strlen(path);
        if (n + 1 + tl >= sizeof(cand)) continue;
        cand[n] = '/';
        memcpy(cand + n + 1, path, tl + 1);
        execve(cand, (char**)argv, environ);
        if (errno != 2) return -1;   // real failure (not mere absence)
        enoent = 1;
    }
    (void)enoent;
    errno = 2;
    return -1;
}

// execl: varargs -> argv -> execvp. Never returns on success.
int execl(const char* path, const char* arg0, ...) {
    if (!path) { errno = 14; return -1; }
    char* argv[64];
    int n = 0;
    argv[n++] = (char*)arg0;
    va_list ap;
    va_start(ap, arg0);
    const char* a;
    while (n < 63 && (a = va_arg(ap, const char*)) != 0)
        argv[n++] = (char*)a;
    va_end(ap);
    argv[n] = 0;
    return execvp(path, argv);
}
void _exit(int rc) { exit(rc); }
// select over the kernel fd readiness map. fd_set is a 32-bit mask
// (FD_SETSIZE 32); the kernel reports per-fd readable/writable state.
// timeout (timeval*) bounds the sleep+retry loop; NULL waits forever.
int select(int nfds, void* rfds, void* wfds, void* efds, void* timeout) {
    (void)efds;
    unsigned rmask = rfds ? *(unsigned*)rfds : 0;
    unsigned wmask = wfds ? *(unsigned*)wfds : 0;
    long total_us = -1;                       // -1 = block forever
    if (timeout) {
        struct timeval* tv = (struct timeval*)timeout;
        total_us = tv->tv_sec * 1000000L + tv->tv_usec;
    }
    unsigned long budget = 0;
    for (;;) {
        unsigned r = rmask, w = wmask;
        int n = (int)__syscall3(SYS_SOCK_SELECT, (uint32_t)nfds,
                                (uint32_t)(rfds ? (void*)&r : 0),
                                (uint32_t)(wfds ? (void*)&w : 0));
        if (n > 0) {
            if (rfds) *(unsigned*)rfds = r;
            if (wfds) *(unsigned*)wfds = w;
            return n;
        }
        if (n < 0) return chk(n);
        if (total_us == 0) {                  // poll once, no wait
            if (rfds) *(unsigned*)rfds = 0;
            if (wfds) *(unsigned*)wfds = 0;
            return 0;
        }
        if (total_us > 0 && ++budget > (unsigned long)(total_us / 1000) + 1)
            return 0;                         // timed out
        __syscall1(SYS_PROCESS_SLEEP, 1);
    }
}
#define WNOHANG 1
int waitpid(int pid, int* status, int options) {
    // posix: pid -1 waits for any child. Kernel SYS_WAIT returns the raw
    // exit code (>=0), -EAGAIN while a child runs, -ECHILD when none exist.
    // Status is posix-encoded: normal exit -> (code & 0xff) << 8.
    if (pid == 0 || pid < -1) { errno = EINVAL; return -1; }
    // A waiting parent can't consume console input — hand stdin off so a
    // foreground child (python REPL, another shell) can claim it on its
    // first read. Ownership auto-returns when this process reads again.
    if (!(options & WNOHANG))
        __syscall0(SYS_STDIN_RELEASE);
    for (;;) {
        uint32_t rp = 0;
        int n;
        if (pid == -1)
            n = (int)__syscall2(SYS_WAIT, 0xFFFFFFFFu, (uint32_t)&rp);
        else {
            n = (int)__syscall2(SYS_WAIT, (uint32_t)pid, 0);
            rp = (uint32_t)pid;
        }
        if (n == -11) {
            if (options & WNOHANG) return 0;
            __syscall1(SYS_PROCESS_SLEEP, 1);
            continue;
        }
        if (n < 0) { errno = -n; return -1; }
        // kernel contract: 0..255 normal exit, bit30|sig = signal death.
        if (status) {
            if (n & 0x40000000)
                *status = n & 0x7f;                     // WIFSIGNALED: low 7 bits
            else
                *status = (n & 0xff) << 8;              // WIFEXITED
        }
        return (int)rp;
    }
}
// spawn(path, args) — non-POSIX convenience: launch an ELF/GEXE by path,
// returns child pid or -1. Pair with waitpid().
int spawn(const char* path, const char* args) {
    if (!path) return -1;
    return (int)__syscall2(SYS_SPAWN, (unsigned)path, (unsigned)(args ? args : 0));
}
// spawn2(path, args, in_fd, out_fd) — like spawn but grafts the caller's
// fds as the child's stdin/stdout. -1 keeps the default console handles.
int spawn2(const char* path, const char* args, int in_fd, int out_fd) {
    if (!path) return -1;
    return (int)__syscall4(SYS_SPAWN2, (unsigned)path,
                           (unsigned)(args ? args : 0),
                           (unsigned)(in_fd < 0 ? -1 : in_fd),
                           (unsigned)(out_fd < 0 ? -1 : out_fd));
}
// spawn3(path, args, in_fd, out_fd, err_fd) — spawn2 + stderr grafting
// through SYS_SPAWN3 (the err fd travels in edi as the 5th syscall arg).
int spawn3(const char* path, const char* args, int in_fd, int out_fd, int err_fd) {
    if (!path) return -1;
    return (int)__syscall5(SYS_SPAWN3, (unsigned)path,
                           (unsigned)(args ? args : 0),
                           (unsigned)(in_fd < 0 ? -1 : in_fd),
                           (unsigned)(out_fd < 0 ? -1 : out_fd),
                           (unsigned)(err_fd < 0 ? -1 : err_fd));
}
// Yield console stdin ownership so a foreground child can claim it.
int stdin_release(void) { return (int)__syscall0(SYS_STDIN_RELEASE); }
int atexit(void (*fn)(void)) { (void)fn; return 0; }
int getline(char** lineptr, unsigned* n, FILE* f) {
    if (!f || !lineptr) return -1;
    if (!*lineptr || !n || *n < 16) {
        char* nb = (char*)malloc(1024);
        if (!nb) return -1;
        *lineptr = nb;
        if (n) *n = 1024;
    }
    unsigned cap = *n;
    char* s = *lineptr;
    int i = 0, c;
    while ((c = fgetc(f)) >= 0) {
        if (i + 2 >= (int)cap) {
            unsigned ncap = cap * 2;
            char* nb = (char*)realloc(*lineptr, ncap);
            if (!nb) break;
            *lineptr = s = nb;
            cap = *n = ncap;
        }
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    if (c < 0 && i == 0) return -1;
    s[i] = 0;
    return i;
}

// ---------------- uuid (uniqueness via counter + time + stack entropy) ------
void uuid_generate(unsigned char out[16]) {
    static unsigned seq = 0x5eED;
    unsigned t;
    __asm__ volatile("rdtsc" : "=a"(t) : : "edx");
    t ^= (unsigned)(uintptr_t)&out;
    seq += 0x9E3779B9u;
    unsigned s0 = seq ^ t, s1 = seq * 2654435761u + (unsigned)time(0);
    for (int i = 0; i < 16; i++) {
        s0 ^= s0 << 13; s0 ^= s0 >> 17; s0 ^= s0 << 5;
        s1 = s1 * 1664525u + 1013904223u;
        out[i] = (unsigned char)(s0 ^ s1);
    }
    out[6] = (out[6] & 0x0F) | 0x40;   // v4
    out[8] = (out[8] & 0x3F) | 0x80;   // variant 1
}
void uuid_unparse(const unsigned char uu[16], char* out) {
    static const char* h = "0123456789abcdef";
    for (int i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) *out++ = '-';
        *out++ = h[uu[i] >> 4];
        *out++ = h[uu[i] & 15];
    }
    *out = 0;
}
void uuid_unparse_lower(const unsigned char uu[16], char* out) { uuid_unparse(uu, out); }
void uuid_unparse_upper(const unsigned char uu[16], char* out) {
    uuid_unparse(uu, out);
    for (char* p = out; *p; p++) *p = (char)toupper(*p);
}
int uuid_parse(const char* in, unsigned char uu[16]) {
    int nib = 0, byte = 0;
    if (!in) return -1;
    for (const char* p = in; *p && byte < 16; p++) {
        int v;
        if (*p == '-') continue;
        if (*p >= '0' && *p <= '9') v = *p - '0';
        else if (*p >= 'a' && *p <= 'f') v = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'F') v = *p - 'A' + 10;
        else return -1;
        if (nib == 0) { uu[byte] = (unsigned char)(v << 4); nib = 1; }
        else { uu[byte] |= (unsigned char)v; nib = 0; byte++; }
    }
    return byte == 16 ? 0 : -1;
}

// ---------------- math (declared in math.h) --------------------------------
double sqrt(double x) {
    if (x <= 0) return 0;
    double r = x > 1 ? x : 1;
    for (int i = 0; i < 60; i++) r = (r + x / r) * 0.5;
    return r;
}
double exp(double x) {
    if (x < -700) return 0;
    if (x > 700) return 1e300;
    // e^x = 2^k * e^r, r = x - k*ln2
    int k = (int)(x * 1.4426950408889634 + (x >= 0 ? 0.5 : -0.5));
    double r = x - k * 0.6931471805599453;
    double s = 1.0, term = 1.0;
    for (int i = 1; i <= 24; i++) { term *= r / i; s += term; }
    // scale by 2^k
    if (k > 0) { for (int i = 0; i < k; i++) s *= 2; }
    else if (k < 0) { for (int i = 0; i < -k; i++) s *= 0.5; }
    return s;
}
double log(double x) {
    if (x <= 0) return -1e300;
    // reduce to [sqrt(.5), sqrt(2)) via binary exponent
    int e = 0;
    while (x >= 2.0) { x *= 0.5; e++; }
    while (x < 1.0) { x *= 2.0; e--; }
    if (x > 1.4142135623730951) { x *= 0.5; e++; }
    double t = (x - 1) / (x + 1);
    double t2 = t * t, s = 0, term = t;
    for (int i = 1; i < 40; i += 2) { s += term / i; term *= t2; }
    return e * 0.6931471805599453 + 2 * s;
}
double pow(double x, double y) { return exp(y * log(x)); }
double log10(double x) { return log(x) / 2.302585092994046; }
double sin(double x) {
    // reduce to [-pi, pi]
    while (x > 3.141592653589793) x -= 6.283185307179586;
    while (x < -3.141592653589793) x += 6.283185307179586;
    double x2 = x * x, s = x, term = x;
    for (int i = 1; i < 12; i++) { term *= -x2 / ((2.0 * i) * (2.0 * i + 1)); s += term; }
    return s;
}
double cos(double x) { return sin(x + 1.5707963267948966); }
double tan(double x) { return sin(x) / cos(x); }
double atan2(double y, double x) {
    if (x == 0) return y > 0 ? 1.5707963267948966 : -1.5707963267948966;
    double r = y / x;
    if (r < 0) r = -r;
    // atan via arctan series w/ argument reduction atan(r)=pi/4+atan((r-1)/(r+1)) for r>1
    double a;
    if (r > 1) a = 0.7853981633974483 + atan2((r - 1), (r + 1));
    else {
        double r2 = r * r, t = r; a = 0;
        for (int i = 1; i < 40; i += 2) {
            double c = t / i; a += (i % 4 == 1) ? c : -c;
            t *= r2;
        }
    }
    if (x < 0) a = y >= 0 ? 3.141592653589793 - a : -3.141592653589793 + a;
    else if (y < 0) a = -a;
    return a;
}
double copysign(double x, double y) { return y < 0 ? -fabs(x) : fabs(x); }
// erf/erfc: Abramowitz-Stegun 7.1.26 (|err| < 1.5e-7).
double erf(double x) {
    double s = x < 0 ? -1.0 : 1.0;
    double ax = x < 0 ? -x : x;
    double t = 1.0 / (1.0 + 0.3275911 * ax);
    double y = 1.0 - (((((1.061405429 * t - 1.453152027) * t) + 1.421413741) * t
                      - 0.284496736) * t + 0.254829592) * t * exp(-ax * ax);
    return s * y;
}
double erfc(double x) { return 1.0 - erf(x); }
int isnan(double x) { return x != x; }
int isinf(double x) { return !isnan(x) && x - x != 0; }
int isfinite(double x) { return !isnan(x) && !isinf(x); }
int signbit(double x) { union { double d; uint32_t u[2]; } c; c.d = x; return (int)(c.u[1] >> 31); }

double atan(double x) { return atan2(x, 1.0); }
double asin(double x) {
    if (x > 1.0 || x < -1.0 || x != x) return 0.0 / 0.0;
    if (x == 1.0) return 1.5707963267948966;
    if (x == -1.0) return -1.5707963267948966;
    return atan2(x, sqrt(1.0 - x * x));
}
double acos(double x) {
    if (x > 1.0 || x < -1.0 || x != x) return 0.0 / 0.0;
    return atan2(sqrt(1.0 - x * x), x);
}
double trunc(double x) {
    if (x != x || x - x != 0) return x;               // nan/inf passthrough
    if (x > 4503599627370496.0 || x < -4503599627370496.0) return x;
    return (double)(int64_t)x;
}
double modf(double x, double* ip) {
    double t = trunc(x);
    if (ip) *ip = t;
    return x - t;
}
double frexp(double x, int* e) {
    union { double d; uint32_t u[2]; } c;
    c.d = x;
    int expf = (int)((c.u[1] >> 20) & 0x7FF);
    if (e) *e = (expf == 0 || expf == 0x7FF) ? 0 : expf - 1022;
    if (expf == 0 || expf == 0x7FF) return x;         // 0, subnormal, inf, nan
    c.u[1] = (c.u[1] & 0x800FFFFFu) | (1022u << 20);  // exponent -> -1, mantissa in [0.5,1)
    return c.d;
}
double ldexp(double x, int e) {
    union { double d; uint32_t u[2]; } c;
    c.d = x;
    int expf = (int)((c.u[1] >> 20) & 0x7FF);
    if (x == 0 || expf == 0x7FF) return x;
    int ne = expf + e;
    if (ne <= 0) {                                    // underflow -> subnormal/zero
        for (int i = 0; i < -ne; i++) x *= 0.5;
        return x * 0.5;
    }
    if (ne >= 0x7FF) return signbit(x) ? -1.0 / 0.0 : 1.0 / 0.0;
    c.u[1] = (c.u[1] & 0x800FFFFFu) | ((uint32_t)ne << 20);
    return c.d;
}
float frexpf(float x, int* e) { double d = x; int ee = 0; double r = frexp(d, &ee); if (e) *e = ee; return (float)r; }
float ldexpf(float x, int e) { return (float)ldexp((double)x, e); }
double fmin(double a, double b) { return (a < b || isnan(b)) ? a : b; }
double fmax(double a, double b) { return (a > b || isnan(b)) ? a : b; }
double log2(double x) { return log(x) * 1.4426950408889634; }
double exp2(double x) { return exp(x * 0.6931471805599453); }
double expm1(double x) {
    if (fabs(x) < 1e-5) return x + x * x * 0.5 + x * x * x / 6.0;  // series — avoids cancel
    return exp(x) - 1.0;
}
double log1p(double x) {
    double u = 1.0 + x;
    if (u == 1.0) return x;
    return log(u) * (x / (u - 1.0));                  // correction for small x
}
double cbrt(double x) {
    double r = pow(fabs(x), 1.0 / 3.0);
    return x < 0 ? -r : r;
}
double sinh(double x) { double e = exp(x); return (e - 1.0 / e) * 0.5; }
double cosh(double x) { double e = exp(x); return (e + 1.0 / e) * 0.5; }
double tanh(double x) { double e = exp(2.0 * x); return (e - 1.0) / (e + 1.0); }
double asinh(double x) { return log(x + sqrt(x * x + 1.0)); }
double acosh(double x) { return log(x + sqrt(x * x - 1.0)); }
double atanh(double x) { return 0.5 * log((1.0 + x) / (1.0 - x)); }
double hypot(double x, double y) {
    x = fabs(x); y = fabs(y);
    if (x < y) { double t = x; x = y; y = t; }
    if (x == 0) return 0;
    double r = y / x;
    return x * sqrt(1.0 + r * r);
}

// system("prog args...") — resolves prog via /APPS, runs it, waits.
// Returns the child's exit code, or -1 if it couldn't be spawned.
int system(const char* cmd) {
    if (!cmd || !*cmd) return -1;
    char prog[48];
    unsigned i = 0;
    while (*cmd == ' ') cmd++;
    while (cmd[i] && cmd[i] != ' ' && i < sizeof(prog) - 1) {
        prog[i] = cmd[i]; i++;
    }
    prog[i] = 0;
    const char* args = cmd + i;
    while (*args == ' ') args++;
    if (!*args) args = 0;
    int pid = spawn_resolved(prog, args);
    if (pid < 0) return -1;
    int status = 0;
    waitpid(pid, &status, 0);
    return status;
}
long lround(double x) { return (long)round(x); }

// ---------------- misc link deps for taskwarrior ---------------------------
float fabsf(float v) { return v < 0 ? -v : v; }
float floorf(float v) { return (float)floor(v); }
float ceilf(float v) { return (float)ceil(v); }
float sqrtf(float v) { return (float)sqrt(v); }
float truncf(float v) { return (float)trunc(v); }
float copysignf(float x, float y) { return y < 0 ? -fabsf(x) : fabsf(x); }
double rint(double v) { return round(v); }
float rintf(float v) { return (float)round(v); }
int access(const char* path, int mode) {
    (void)mode;
    struct stat st;
    return stat(path, &st) == 0 ? 0 : -1;   // existence check only
}
int rmdir(const char* path) {
    return chk((int)__syscall1(SYS_RMDIR, (uint32_t)path));
}
int getuid(void) { return 0; }
int geteuid(void) { return 0; }
int getgid(void) { return 0; }
int getegid(void) { return 0; }
int ioctl(int fd, unsigned long req, ...) { (void)fd; (void)req; return -1; }
// termios over SYS_TCGETATTR/SYS_TCSETATTR — the kernel keeps one lflag
// word per process (ISIG/ICANON/ECHO); i/o/cc/cflag flags are stubs kept
// at defaults since the console has one mode.
#define SYS_TCGETATTR 73
#define SYS_TCSETATTR 74
#define SYS_APPGET     75

// appget(op, s, arg3) — package-manager control for user apps.
// ops: 1=install_pkg(name) 2=list 3=set_repo(url) 4=get_repo(buf,len)
//      5=busy 6=install_url(url,name)
int appget(int op, const void* s, const void* arg3) {
    return chk((int)__syscall4(SYS_APPGET, (uint32_t)op,
                               (uint32_t)s, (uint32_t)arg3, 0));
}
int tcgetattr(int fd, struct termios* t) {
    if (!t) { errno = 14; return -1; }
    memset(t, 0, sizeof(*t));
    t->c_lflag = 0;
    int r = (int)__syscall2(SYS_TCGETATTR, (uint32_t)fd, (uint32_t)&t->c_lflag);
    if (r < 0) { errno = -r; return -1; }
    return 0;
}
int tcsetattr(int fd, int act, const struct termios* t) {
    if (!t) { errno = 14; return -1; }
    int r = (int)__syscall3(SYS_TCSETATTR, (uint32_t)fd, (uint32_t)act,
                            (uint32_t)&((struct termios*)t)->c_lflag);
    if (r < 0) { errno = -r; return -1; }
    return 0;
}
void cfmakeraw(struct termios* t) { if (t) t->c_lflag &= ~(ISIG | ICANON | ECHO); }
int tcdrain(int fd) { (void)fd; return 0; }
int tcflush(int fd, int sel) { (void)fd; (void)sel; return 0; }
int tcgetpgrp(int fd) { (void)fd; return getpid(); }
int tcsetpgrp(int fd, int pg) { (void)fd; (void)pg; return 0; }
int ftime(void* tp) { (void)tp; return -1; }
clock_t clock(void) {
    struct tms t;
    if (times(&t) < 0) return (clock_t)-1;
    return t.tms_utime + t.tms_stime;
}
int fcntl(int fd, int cmd, ...) {
    va_list ap; va_start(ap, cmd); int arg = va_arg(ap, int); va_end(ap);
    if (cmd == F_DUPFD || cmd == F_DUPFD_CLOEXEC) {
        int nfd = dup(fd);
        if (nfd >= 0 && nfd < arg) { int r = dup2(fd, arg); close(nfd); return r < 0 ? -1 : arg; }
        return nfd;
    }
    if (cmd == F_GETFD) return 0;
    if (cmd == F_SETFD) return 0;
    if (cmd == F_GETFL) return 0;
    if (cmd == F_SETFL) return 0;
    return 0;
}
#include "sys/socket.h"
// schk — POSIX -1-and-errno mapping for socket calls. Sockets are
// nonblocking by design; runtimes (DNA, QuickJS) poll with select().
static int schk(int r) { if (r < 0) { errno = -r; return -1; } return r; }
int socket(int af, int type, int proto) {
    (void)proto;
    return schk((int)__syscall3(SYS_SOCK_SOCKET, (uint32_t)af, (uint32_t)type, 0));
}
int connect(int fd, const void* sa, int len) {
    (void)len;
    int n = (int)__syscall3(SYS_SOCK_CONNECT, (uint32_t)fd, (uint32_t)sa, 0);
    // Kernel -EAGAIN = handshake in flight → -1/EINPROGRESS (the caller
    // re-calls connect() or selects for writability).
    if (n == -11) { errno = 115; return -1; }              // EINPROGRESS
    return schk(n);
}
// Upgrade an established TCP socket to TLS (OpenSSL's SSL_set_fd+SSL_connect
// pattern): socket() -> connect() until established -> tls_wrap(). The kernel
// runs the BearSSL client; -1/EINPROGRESS means keep polling, 0 = secure.
int tls_wrap(int fd, const char* hostname) {
    int n = (int)__syscall2(SYS_SOCK_TLS_CONNECT, (uint32_t)fd, (uint32_t)hostname);
    if (n == -11) { errno = 115; return -1; }              // EINPROGRESS
    return schk(n);
}
int send(int fd, const void* buf, int len, int flags) {
    (void)flags;
    int n = (int)__syscall3(SYS_SOCK_SEND, (uint32_t)fd, (uint32_t)buf, (uint32_t)len);
    if (n == -11) { errno = 11; return -1; }               // EAGAIN
    return schk(n);
}
int recv(int fd, void* buf, int len, int flags) {
    (void)flags;
    int n = (int)__syscall3(SYS_SOCK_RECV, (uint32_t)fd, (uint32_t)buf, (uint32_t)len);
    if (n == -11) { errno = 11; return -1; }               // EAGAIN
    return schk(n);
}
// gethostbyname via SYS_SOCK_DNS — the kernel state machine returns -EAGAIN
// while a query is in flight, so we sleep+retry like read() does.
static char ghb_name[128];
static uint32_t ghb_addr_list_mem[2];
static char* ghb_addr_list[2];
static struct hostent ghb_ent;
struct hostent* gethostbyname(const char* name) {
    if (!name) return 0;
    int i;
    for (i = 0; i < 127 && name[i]; i++) ghb_name[i] = name[i];
    ghb_name[i] = 0;
    for (int tries = 0; tries < 200000; tries++) {
        int n = (int)__syscall3(SYS_SOCK_DNS, (uint32_t)ghb_name, (uint32_t)&ghb_addr_list_mem[0], 0);
        if (n == -11) { __syscall1(SYS_PROCESS_SLEEP, 1); continue; }
        if (n < 0 || ghb_addr_list_mem[0] == 0) return 0;
        // POSIX: h_addr_list entries are network byte order — the kernel DNS
        // gives us its internal host-order u32, so convert before publishing.
        ghb_addr_list_mem[0] = htonl(ghb_addr_list_mem[0]);
        ghb_addr_list[0] = (char*)&ghb_addr_list_mem[0];
        ghb_addr_list[1] = 0;
        ghb_ent.h_name = ghb_name;
        ghb_ent.h_addr_list = ghb_addr_list;
        ghb_ent.h_addrtype = 2;   // AF_INET
        ghb_ent.h_length = 4;
        return &ghb_ent;
    }
    return 0;
}
unsigned short htons(unsigned short v) { return (unsigned short)((v << 8) | (v >> 8)); }
unsigned int htonl(unsigned int v) {
    return ((v & 0xFFu) << 24) | ((v & 0xFF00u) << 8) |
           ((v >> 8) & 0xFF00u) | ((v >> 24) & 0xFFu);
}
unsigned short ntohs(unsigned short v) { return htons(v); }
unsigned int ntohl(unsigned int v) { return htonl(v); }
int shutdown(int fd, int how) {
    return schk((int)__syscall3(SYS_SOCK_SHUTDOWN, (uint32_t)fd, (uint32_t)how, 0));
}
int bind(int fd, const void* sa, int len) {
    (void)len;
    return schk((int)__syscall3(SYS_SOCK_BIND, (uint32_t)fd, (uint32_t)sa, 0));
}
int listen(int fd, int backlog) {
    return schk((int)__syscall3(SYS_SOCK_LISTEN, (uint32_t)fd, (uint32_t)backlog, 0));
}
int accept(int fd, void* sa, void* len) {
    (void)sa; (void)len;
    int n = (int)__syscall3(SYS_SOCK_ACCEPT, (uint32_t)fd, 0, 0);
    if (n == -11) { errno = 11; return -1; }              // EWOULDBLOCK
    return schk(n);
}
int sendto(int fd, const void* buf, int len, int flags, const void* sa, int salen) {
    (void)flags; (void)salen;
    if (sa) {
        int n = (int)__syscall4(SYS_SOCK_SENDTO, (uint32_t)fd, (uint32_t)buf,
                                (uint32_t)len, (uint32_t)sa);
        if (n == -11) { errno = 11; return -1; }
        return schk(n);
    }
    return send(fd, buf, len, 0);
}
int recvfrom(int fd, void* buf, int len, int flags, void* sa, void* salen) {
    (void)flags; (void)salen;
    if (sa) {
        int n = (int)__syscall4(SYS_SOCK_RECVFROM, (uint32_t)fd, (uint32_t)buf,
                                (uint32_t)len, (uint32_t)sa);
        if (n == -11) { errno = 11; return -1; }
        return schk(n);
    }
    return recv(fd, buf, len, 0);
}
int getsockname(int fd, void* sa, void* len) {
    (void)len;
    return schk((int)__syscall3(SYS_SOCK_GETNAME, (uint32_t)fd, 0, (uint32_t)sa));
}
int getpeername(int fd, void* sa, void* len) {
    (void)len;
    return schk((int)__syscall3(SYS_SOCK_GETNAME, (uint32_t)fd, 1, (uint32_t)sa));
}
int setsockopt(int fd, int lvl, int opt, const void* v, int l) {
    (void)fd; (void)lvl; (void)opt; (void)v; (void)l; return 0;
}
int getsockopt(int fd, int lvl, int opt, void* v, void* l) {
    (void)fd; (void)lvl; (void)opt; (void)v; (void)l;
    errno = 92; return -1;                       // ENOPROTOOPT
}
int socketpair(int af, int type, int proto, int sv[2]) {
    (void)af; (void)type; (void)proto; (void)sv;
    errno = 38; return -1;                       // ENOSYS
}
int accept4(int fd, void* sa, void* len, int flags) {
    (void)flags;
    return accept(fd, sa, len);
}
int sendmsg(int fd, const void* msg, int flags) {
    (void)msg; (void)flags;
    errno = 38; return -1;                       // ENOSYS
}
int recvmsg(int fd, void* msg, int flags) {
    (void)msg; (void)flags;
    errno = 38; return -1;                       // ENOSYS
}

/* inet_* — IPv4 dotted-decimal helpers (arpa/inet.h). */
#include "arpa/inet.h"
static int inet_parse4(const char* cp, unsigned* out) {
    unsigned a = 0, n = 0, dots = 0;
    const char* p = cp;
    if (!cp || !*cp) return 0;
    while (*p) {
        if (*p >= '0' && *p <= '9') { a = a * 10 + (*p - '0'); if (a > 255) return 0; n++; }
        else if (*p == '.') {
            if (!n || dots == 3) return 0;
            dots++; a = 0; n = 0;
        } else return 0;
        p++;
    }
    if (dots != 3 || !n) return 0;
    *out = 0;
    /* recompute — store octets */
    {
        unsigned o[4]; int i = 0, v = 0, c = 0;
        for (p = cp; ; p++) {
            if (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); c = 1; }
            else { if (!c) return 0; o[i++] = (unsigned)v; v = 0; c = 0; if (!*p) break; }
        }
        if (i != 4) return 0;
        *out = (o[0] << 24) | (o[1] << 16) | (o[2] << 8) | o[3];
    }
    return 1;
}
in_addr_t inet_addr(const char* cp) {
    unsigned a;
    if (!inet_parse4(cp, &a)) return (in_addr_t)~0u;
    return htonl(a);
}
int inet_aton(const char* cp, struct in_addr* addr) {
    unsigned a;
    if (!inet_parse4(cp, &a)) return 0;
    if (addr) addr->s_addr = htonl(a);
    return 1;
}
char* inet_ntoa(struct in_addr in) {
    static char buf[16];
    unsigned a = ntohl(in.s_addr);
    int n = snprintf(buf, sizeof(buf), "%u.%u.%u.%u",
                     (a >> 24) & 255, (a >> 16) & 255, (a >> 8) & 255, a & 255);
    (void)n;
    return buf;
}
const char* inet_ntop(int af, const void* src, char* dst, unsigned int size) {
    if (af != AF_INET || !src || !dst || size < INET_ADDRSTRLEN) return 0;
    const unsigned char* b = (const unsigned char*)src;
    int n = snprintf(dst, size, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
    return n < 0 || (unsigned)n >= size ? 0 : dst;
}
int inet_pton(int af, const char* src, void* dst) {
    if (af != AF_INET || !src || !dst) return 0;
    unsigned a;
    if (!inet_parse4(src, &a)) return 0;
    ((unsigned char*)dst)[0] = (unsigned char)(a >> 24);
    ((unsigned char*)dst)[1] = (unsigned char)(a >> 16);
    ((unsigned char*)dst)[2] = (unsigned char)(a >> 8);
    ((unsigned char*)dst)[3] = (unsigned char)a;
    return 1;
}
in_addr_t inet_netof(in_addr_t in) { return ntohl(in) & 0xff; }
in_addr_t inet_lnaof(in_addr_t in) { return ntohl(in) & ~0xffU; }
struct in_addr inet_makeaddr(in_addr_t net, in_addr_t lna) {
    struct in_addr r;
    r.s_addr = htonl((ntohl(net) & ~0xffU) | (lna & 0xff));
    return r;
}
unsigned int inet_network(const char* cp) {
    unsigned a;
    if (!inet_parse4(cp, &a)) return (unsigned)~0u;
    return htonl(a & 0xffffff00U);
}
char* inet_neta(in_addr_t net, char* buf, unsigned int len) {
    if (!buf || len < 16) return 0;
    struct in_addr a;
    a.s_addr = net;
    snprintf(buf, len, "%s", inet_ntoa(a));
    return buf;
}

struct hostent* gethostbyaddr(const void* addr, int len, int type) {
    (void)addr; (void)len; (void)type;
    return 0;
}
char* hstrerror(int err) {
    switch (err) {
    case 1: return (char*)"Authoritative answer: host not found";
    case 2: return (char*)"Non-Authoritative answer: host not found";
    case 3: return (char*)"Non-recoverable errors";
    case 4: return (char*)"Valid name, no data record of requested type";
    default: return (char*)"Unknown error";
    }
}

/* utime/utimes — the FS doesn't track mtimes yet; accept and no-op. */
#include "utime.h"
int utime(const char* path, const struct utimbuf* times) {
    (void)path; (void)times;
    return 0;
}
int utimes(const char* path, const void* times) {
    (void)path; (void)times;
    return 0;
}

/* syslog — no syslog daemon; echo to serial so messages aren't lost. */
#include "syslog.h"
void openlog(const char* ident, int option, int facility) {
    (void)ident; (void)option; (void)facility;
}
void closelog(void) {}
int setlogmask(int maskpri) { (void)maskpri; return 0; }
void syslog(int priority, const char* format, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, format);
    int n = vsnprintf(buf, sizeof(buf), format, ap);
    va_end(ap);
    if (n < 0) return;
    char line[280];
    snprintf(line, sizeof(line), "SYSLOG[%d]: %s\n", priority, buf);
    write(2, line, strlen(line));
}

/* popen/pclose — no subprocess facility; return failure cleanly. */
FILE* popen(const char* cmd, const char* type) {
    (void)cmd; (void)type;
    errno = 38; return 0;                        // ENOSYS
}
int pclose(FILE* f) {
    (void)f;
    errno = 38; return -1;                       // ENOSYS
}
int chown(const char* path, int owner, int group) {
    (void)path; (void)owner; (void)group;
    errno = 38; return -1;                       // ENOSYS
}
int lchown(const char* path, int owner, int group) {
    return chown(path, owner, group);
}

/* locale — fixed "C" locale; Lua/MicroPython only need decimal_point == '.'. */
#include "locale.h"
char* setlocale(int category, const char* locale) {
    (void)category;
    if (!locale || !*locale || !strcmp(locale, "C") || !strcmp(locale, "POSIX"))
        return (char*)"C";
    return 0;
}
struct lconv* localeconv(void) {
    static struct lconv lc = { (char*)".", (char*)"" };
    return &lc;
}

// ---------------- getopt (POSIX option parsing) ----------------
int optind = 1, opterr = 1, optopt = 0;
char* optarg = 0;
int getopt(int argc, char* const argv[], const char* optstring) {
    static int sp = 1;
    optarg = 0;
    if (optind >= argc || !argv[optind] || argv[optind][0] != '-' ||
        !argv[optind][1] || !strcmp(argv[optind], "--")) {
        if (optind < argc && argv[optind] && !strcmp(argv[optind], "--")) optind++;
        sp = 1;
        return -1;
    }
    char c = argv[optind][sp];
    const char* p = strchr(optstring, c);
    optopt = c;
    if (!p || c == ':') {
        sp = 1; optind++;
        return '?';
    }
    if (p[1] == ':') {                    // option takes an argument
        if (argv[optind][sp + 1]) { optarg = &argv[optind][sp + 1]; optind++; }
        else if (optind + 1 < argc) { optarg = argv[optind + 1]; optind += 2; }
        else {
            if (opterr) { char e[] = "option requires arg\n"; write(2, e, sizeof(e) - 1); }
            sp = 1; optind++;
            return optstring[0] == ':' ? ':' : '?';
        }
        sp = 1;
        return c;
    }
    if (!argv[optind][++sp]) { sp = 1; optind++; }
    return c;
}

// ---------------- temp file names ----------------
static unsigned tmp_counter = 0;
char* mktemp(char* tmpl) {
    // Replace trailing Xs with a unique suffix derived from pid+counter.
    int len = (int)strlen(tmpl);
    int xs = 0;
    while (xs < len && tmpl[len - 1 - xs] == 'X') xs++;
    if (!xs) return tmpl;
    unsigned n = ((unsigned)getpid() << 8) ^ ++tmp_counter;
    const char* digits = "0123456789abcdefghijklmnopqrstuvwxyz";
    for (int i = len - xs; i < len; i++) { tmpl[i] = digits[n % 36]; n /= 36; }
    return tmpl;
}
int mkstemp(char* tmpl) {
    for (int tries = 0; tries < 8; tries++) {
        mktemp(tmpl);
        int fd = open(tmpl, 2 /*O_RDWR*/);
        if (fd >= 0) return fd;
        int fd2 = open(tmpl, 1);            // O_WRONLY + create via kernel bit
        if (fd2 >= 0) return fd2;
    }
    return -1;
}

// ---------------- misc POSIX gaps ----------------
static int umask_val = 022;
int umask(int m) { int old = umask_val; umask_val = m & 0777; return old; }
int link(const char* a, const char* b) { (void)a; (void)b; errno = 38; return -1; }
int symlink(const char* a, const char* b) { (void)a; (void)b; errno = 38; return -1; }
ssize_t readlink(const char* path, char* buf, size_t size) {
    (void)path; (void)buf; (void)size; errno = 38; return -1;
}
// No kernel flock — report success so File#flock doesn't raise.
int flock(int fd, int operation) { (void)fd; (void)operation; return 0; }
int chroot(const char* path) { (void)path; errno = 1; return -1; }
long sysconf(int name) {
    switch (name) {
        case 1: return 4096;            // _SC_PAGESIZE / _SC_PAGE_SIZE
        case 2: return 256;             // _SC_OPEN_MAX
        case 3: return 100;             // _SC_CLK_TCK
        case 4: return 131072;          // _SC_ARG_MAX
        case 5: return 1024;            // _SC_GETGR_R_SIZE_MAX
        case 6: return 1024;            // _SC_GETPW_R_SIZE_MAX
        default: return -1;
    }
}

// ---------------- rand ----------------
static unsigned long rand_state = 1;
int rand(void) { rand_state = rand_state * 1103515245ul + 12345ul; return (int)((rand_state >> 16) & 0x7fff); }
void srand(unsigned s) { rand_state = s ? s : 1; }
int rand_r(unsigned* s) { if (!s) return rand(); *s = *s * 1103515245ul + 12345ul; return (int)((*s >> 16) & 0x7fff); }

// ---------------- bsearch ----------------
void* bsearch(const void* key, const void* base, unsigned nmemb, unsigned size,
              int (*cmp)(const void*, const void*)) {
    unsigned lo = 0, hi = nmemb;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        const uint8_t* p = (const uint8_t*)base + (uint32_t)mid * size;
        int c = cmp(key, p);
        if (c == 0) return (void*)p;
        if (c < 0) hi = mid; else lo = mid + 1;
    }
    return 0;
}

// ---------------- basename / dirname (libgen.h) ----------------
char* basename(char* path) {
    static char dot[] = ".";
    if (!path || !*path) return dot;
    char* end = path + strlen(path);
    while (end > path + 1 && end[-1] == '/') --end;
    *end = 0;
    char* s = end;
    while (s > path && s[-1] != '/') --s;
    return s;
}
char* dirname(char* path) {
    if (!path || !*path) return (char*)".";
    char* end = path + strlen(path);
    while (end > path + 1 && end[-1] == '/') --end;
    *end = 0;
    char* s = end;
    while (s > path && s[-1] != '/') --s;
    if (s == path) return (char*)".";
    while (s > path + 1 && s[-1] == '/') --s;
    if (s <= path + 1 && path[0] == '/') return (char*)"/";
    *s = 0;
    return path;
}

// ---------------- fnmatch ----------------
#define FNM_PATHNAME 0x01
#define FNM_NOESCAPE 0x02
#define FNM_PERIOD   0x04
int fnmatch(const char* pat, const char* str, int flags) {
    if (!pat || !str) return 1;
    if ((flags & FNM_PERIOD) && *str == '.' && *pat != '.') return 1;
    const char* pp = pat;
    const char* ss = str;
    const char* star_p = 0;
    const char* star_s = 0;
    while (*ss) {
        if (*pp == '*') {
            if ((flags & FNM_PATHNAME) && *ss == '/') goto nomatch;
            star_p = ++pp; star_s = ss; continue;
        }
        if (*pp == '?' && !((flags & FNM_PATHNAME) && *ss == '/')) { pp++; ss++; continue; }
        if (*pp == '[') {
            const char* e = pp + 1;
            int neg = (*e == '!' || *e == '^');
            if (neg) e++;
            int hit = 0;
            for (; *e && *e != ']'; e++) {
                if (e[1] == '-' && e[2] && e[2] != ']') {
                    if (*ss >= (unsigned char)*e && *ss <= (unsigned char)e[2]) hit = 1;
                    e += 2;
                } else if (*ss == *e) hit = 1;
            }
            if (*e == ']' && !(hit == neg)) {
                if ((flags & FNM_PATHNAME) && *ss == '/') goto nomatch;
                pp = e + 1; ss++; continue;
            }
        }
        {
            char pc = *pp;
            if (pc == '\\' && !(flags & FNM_NOESCAPE) && pp[1]) pc = *++pp;
            if (pc == *ss) { pp++; ss++; continue; }
        }
        if (star_p) {
            if ((flags & FNM_PATHNAME) && *ss == '/') goto nomatch;
            ss = ++star_s; pp = star_p; continue;
        }
        nomatch:
        return 1;
    }
    while (*pp == '*') pp++;
    return *pp ? 1 : 0;
}

// ---------------- fscanf / vfscanf ----------------
int vfscanf(FILE* f, const char* fmt, void* ap_) {
    if (!f || !fmt) return -1;
    uint32_t* ap = (uint32_t*)ap_;
    int converted = 0;
    int nc = 0;                    // chars consumed
    while (*fmt) {
        if (isspace((unsigned char)*fmt)) {
            int c;
            do { c = fgetc(f); if (c >= 0) nc++; } while (c >= 0 && isspace(c));
            if (c >= 0) { ungetc(c, f); nc--; }
            fmt++; continue;
        }
        if (*fmt != '%') {
            int c = fgetc(f);
            if (c != (unsigned char)*fmt) { if (c >= 0) ungetc(c, f); return converted; }
            nc++; fmt++; continue;
        }
        fmt++;
        if (*fmt == '%') {
            int c = fgetc(f);
            if (c != '%') { if (c >= 0) ungetc(c, f); return converted; }
            nc++; fmt++; continue;
        }
        int suppress = 0;
        if (*fmt == '*') { suppress = 1; fmt++; }
        int width = 0;
        while (isdigit((unsigned char)*fmt)) width = width * 10 + (*fmt++ - '0');
        int len = 0;
        if (*fmt == 'h') { len = 'h'; fmt++; }
        else if (*fmt == 'l') { len = 'l'; fmt++; if (*fmt == 'l') { len = 2; fmt++; } }
        char spec = *fmt++;
        if (spec == 'n') {
            if (!suppress) *(int*)*ap++ = nc;
            continue;
        }
        if (spec == 'c') {
            int n = width ? width : 1, got = 0;
            char* out = suppress ? 0 : (char*)*ap++;
            while (got < n) {
                int c = fgetc(f);
                if (c < 0) break;
                nc++; if (out) out[got] = (char)c;
                got++;
            }
            if (!got) return converted ? converted : -1;
            if (out) converted++;
            continue;
        }
        if (spec == 's' || spec == '[') {
            uint8_t set[33]; int neg = 0;
            memset(set, 0, sizeof(set));
            if (spec == '[') {
                if (*fmt == '^') { neg = 1; fmt++; }
                if (*fmt == ']') { set[']' >> 3] |= (uint8_t)(1 << (']' & 7)); fmt++; }
                while (*fmt && *fmt != ']') {
                    unsigned char a = (unsigned char)*fmt++;
                    if (*fmt == '-' && fmt[1] && fmt[1] != ']') {
                        fmt++;
                        unsigned char b = (unsigned char)*fmt++;
                        for (int x = a; x <= b; x++) set[x >> 3] |= (uint8_t)(1 << (x & 7));
                    } else set[a >> 3] |= (uint8_t)(1 << (a & 7));
                }
                if (*fmt == ']') fmt++;
            }
            int c;
            if (spec == 's') {
                do { c = fgetc(f); if (c >= 0) nc++; } while (c >= 0 && isspace(c));
                if (c >= 0) { ungetc(c, f); nc--; }
            }
            char* out = suppress ? 0 : (char*)*ap++;
            int n = 0;
            for (;;) {
                c = fgetc(f);
                int ok = (c >= 0);
                if (ok) {
                    if (spec == 's') ok = !isspace(c);
                    else { int in = (set[c >> 3] >> (c & 7)) & 1; ok = in != neg; }
                }
                if (!ok || (width && n >= width)) { if (c >= 0) ungetc(c, f); break; }
                nc++; if (out) out[n] = (char)c;
                n++;
            }
            if (!n) return converted ? converted : -1;
            if (out) { out[n] = 0; converted++; }
            continue;
        }
        if (spec == 'd' || spec == 'i' || spec == 'u' || spec == 'o' ||
            spec == 'x' || spec == 'X' || spec == 'p' ||
            spec == 'f' || spec == 'e' || spec == 'g' ||
            spec == 'F' || spec == 'E' || spec == 'G') {
            int isfloat = (spec == 'f' || spec == 'e' || spec == 'g' ||
                           spec == 'F' || spec == 'E' || spec == 'G');
            int c;
            do { c = fgetc(f); if (c >= 0) nc++; } while (c >= 0 && isspace(c));
            char num[80];
            int nd = 0;
            if ((c == '-' || c == '+') && (!width || nd < width)) {
                num[nd++] = (char)c; c = fgetc(f); nc++;
            }
            while (c >= 0 && nd < (int)sizeof(num) - 1 && (!width || nd < width)) {
                int ok;
                if (isfloat) {
                    ok = isdigit(c) || c == '.' || c == 'e' || c == 'E' ||
                         ((c == '-' || c == '+') && nd > 0 &&
                          (num[nd - 1] == 'e' || num[nd - 1] == 'E'));
                } else {
                    ok = isxdigit(c) || (nd <= 1 && (c == 'x' || c == 'X') && num[0] == '0');
                }
                if (!ok) break;
                num[nd++] = (char)c; nc++;
                c = fgetc(f);
            }
            if (c >= 0) { ungetc(c, f); }
            num[nd] = 0;
            if (!nd || (nd == 1 && (num[0] == '-' || num[0] == '+')))
                return converted ? converted : -1;
            if (isfloat) {
                if (!suppress) {
                    double v = strtod(num, 0);
                    if (len == 0) { *(float*)*ap++ = (float)v; }
                    else { *(double*)*ap = v; ap += 2; }
                    converted++;
                }
            } else {
                if (!suppress) {
                    int base = (spec == 'x' || spec == 'X' || spec == 'p') ? 16
                             : spec == 'o' ? 8 : spec == 'i' ? 0 : 10;
                    if (spec == 'd' || spec == 'i') {
                        long long v = strtoll(num, 0, base);
                        if (len == 2) { *(long long*)*ap = v; ap += 2; }
                        else if (len == 'l') { *(long*)*ap++ = (long)v; }
                        else { *(int*)*ap++ = (int)v; }
                    } else {
                        unsigned long long v = strtoull(num, 0, base);
                        if (len == 2) { *(unsigned long long*)*ap = v; ap += 2; }
                        else if (len == 'l') { *(unsigned long*)*ap++ = (unsigned long)v; }
                        else { *(unsigned*)*ap++ = (unsigned)v; }
                    }
                    converted++;
                }
            }
            continue;
        }
        return converted;   // unknown specifier
    }
    return converted;
}
int fscanf(FILE* f, const char* fmt, ...) {
    void* ap = (void*)(&fmt + 1);
    return vfscanf(f, fmt, ap);
}
int scanf(const char* fmt, ...) {
    void* ap = (void*)(&fmt + 1);
    return vfscanf(stdin, fmt, ap);
}

// ---------------- POSIX regex (Pike VM — no exponential backtracking) -------
// ERE by default (REG_EXTENDED): () | * + ? anchors classes escapes.
// BRE (flag clear): \( \) groups, '*' repeat, '\' '?' '|' are literals.
#define REG_EXTENDED 0x01
#define REG_ICASE    0x02
#define REG_NOSUB    0x04
#define REG_NEWLINE  0x08
#define REG_NOTBOL   0x01
#define REG_NOTEOL   0x02
#define REG_OK        0
#define REG_NOMATCH   1
#define REG_BADPAT    2
#define REG_ESPACE   12
#define REG_ENOSYS   38

typedef struct { int rm_so, rm_eo; } regmatch_t;
typedef struct { uint16_t* ins; int nins; int nsub; int flags; } regex_t;

enum { RI_CHAR = 0, RI_ANY, RI_CLASS, RI_BOL, RI_EOL,
       RI_JMP, RI_SPLIT, RI_SAVE, RI_MATCH };
// RI_CLASS arg: bit7 (0x80) = builtin class, kind=(arg>>2)&0x3F, neg=(arg>>1)&1
//               bit6 (0x40) = inline bitmap, 16 words follow, neg=arg&1

typedef struct { uint16_t* ins; int nins, cap, nsub, flags; } rxw_t;
typedef struct { const char* p; rxw_t* w; int bad; } rxp_t;

static void rx_put(rxw_t* w, int op, int arg) {
    if (w->nins >= w->cap) {
        w->cap = w->cap ? w->cap * 2 : 128;
        w->ins = (uint16_t*)realloc(w->ins, (uint32_t)w->cap * sizeof(uint16_t));
    }
    w->ins[w->nins++] = (uint16_t)((arg << 8) | (op & 0xFF));
}
static void rx_patch(rxw_t* w, int at, int arg) {
    w->ins[at] = (uint16_t)((w->ins[at] & 0xFF) | (arg << 8));
}

// Insert op at 'at' (shift right one). Fix JMP/SPLIT operand targets:
// arg > at bumps; arg == at bumps only when eq_bump.
static void rx_insert(rxw_t* w, int at, int op, int arg, int eq_bump) {
    rx_put(w, 0, 0);
    for (int i = w->nins - 1; i > at; i--) w->ins[i] = w->ins[i - 1];
    w->ins[at] = (uint16_t)((arg << 8) | (op & 0xFF));
    for (int i = 0; i < w->nins; i++) {
        if (i == at) continue;
        int o = w->ins[i] & 0xFF, a = w->ins[i] >> 8;
        if (o == RI_JMP || o == RI_SPLIT) {
            if (a > at || (eq_bump && a == at))
                w->ins[i] = (uint16_t)(((a + 1) << 8) | o);
        } else if (o == RI_CLASS && (a & 0x40)) {
            i += 16;
        }
    }
}

static int rx_cclass_kind(int c) {
    switch (c) { case 'd': case 'D': return 1; case 's': case 'S': return 2;
                 case 'w': case 'W': return 3; }
    return 0;
}
static int rx_cclass_hit(int kind, int neg, int c) {
    int r = 0;
    switch (kind) {
        case 1: r = isdigit(c); break;
        case 2: r = isspace(c); break;
        case 3: r = isalnum(c) || c == '_'; break;
    }
    return neg ? !r : r;
}

static int rx_bracket(rxp_t* r, uint8_t* data) {
    const char* p = r->p;
    int neg = 0;
    memset(data, 0, 32);
    if (*p == '^') { neg = 1; p++; }
    if (*p == ']') { data[']' >> 3] |= (uint8_t)(1 << (']' & 7)); p++; }
    while (*p && *p != ']') {
        int a;
        if (*p == '[' && p[1] == ':') {
            const char* q = p + 2;
            char nm[16]; int i = 0;
            while (*q && *q != ':' && i < 15) nm[i++] = *q++;
            nm[i] = 0;
            int hit = -1;
            for (int c = 0; c < 256; c++) {
                int m = 0;
                if (!strcmp(nm,"alpha")) m = isalpha(c);
                else if (!strcmp(nm,"digit")) m = isdigit(c);
                else if (!strcmp(nm,"alnum")) m = isalnum(c);
                else if (!strcmp(nm,"space")) m = isspace(c);
                else if (!strcmp(nm,"upper")) m = isupper(c);
                else if (!strcmp(nm,"lower")) m = islower(c);
                else if (!strcmp(nm,"punct")) m = ispunct(c);
                else if (!strcmp(nm,"xdigit")) m = isxdigit(c);
                else if (!strcmp(nm,"cntrl")) m = iscntrl(c);
                else if (!strcmp(nm,"graph")) m = isgraph(c);
                else if (!strcmp(nm,"print")) m = isprint(c);
                else if (!strcmp(nm,"blank")) m = isblank(c);
                else break;
                if (m) { data[c >> 3] |= (uint8_t)(1 << (c & 7)); hit = 1; }
            }
            if (*q == ':' && q[1] == ']' && hit >= 0) { p = q + 2; continue; }
        }
        a = (unsigned char)*p++;
        if (*p == '-' && p[1] && p[1] != ']') {
            p++;
            int b = (unsigned char)*p++;
            if (b < a) { int t = a; a = b; b = t; }
            for (int c = a; c <= b; c++) data[c >> 3] |= (uint8_t)(1 << (c & 7));
        } else {
            data[a >> 3] |= (uint8_t)(1 << (a & 7));
        }
    }
    if (*p == ']') p++;
    r->p = p;
    return neg;
}

static void rx_parse_alt(rxp_t* r);

static void rx_atom(rxp_t* r) {
    rxw_t* w = r->w;
    const char* p = r->p;
    int ere = (w->flags & REG_EXTENDED) != 0;
    if (*p == '(' || (!ere && p[0] == '\\' && p[1] == '(')) {
        p += (ere || *p == '(') ? 1 : 2;
        int n = ++w->nsub;
        rx_put(w, RI_SAVE, n * 2);
        r->p = p;
        rx_parse_alt(r);
        p = r->p;
        if ((ere && *p == ')') || (!ere && p[0] == '\\' && p[1] == ')')) {
            p += ere ? 1 : 2;
            rx_put(w, RI_SAVE, n * 2 + 1);
        } else r->bad = REG_BADPAT;
        r->p = p;
        return;
    }
    if (*p == '^') { rx_put(w, RI_BOL, 0); r->p = p + 1; return; }
    if (*p == '$') { rx_put(w, RI_EOL, 0); r->p = p + 1; return; }
    if (*p == '.') { rx_put(w, RI_ANY, 0); r->p = p + 1; return; }
    if (*p == '[') {
        r->p = p + 1;
        uint8_t bits[32];
        int neg = rx_bracket(r, bits);
        rx_put(w, RI_CLASS, 0x40 | neg);
        for (int i = 0; i < 16; i++)
            w->ins[w->nins++] = (uint16_t)(bits[i * 2] | (bits[i * 2 + 1] << 8));
        return;
    }
    if (*p == '\\' && p[1]) {
        int e = p[1];
        int kind = rx_cclass_kind(e);
        if (kind) {
            int neg = (e == 'D' || e == 'S' || e == 'W');
            rx_put(w, RI_CLASS, 0x80 | (kind << 2) | (neg << 1));
        } else {
            rx_put(w, RI_CHAR, (unsigned char)e);
        }
        r->p = p + 2;
        return;
    }
    if (*p) { rx_put(w, RI_CHAR, (unsigned char)*p); r->p = p + 1; }
}

static void rx_branch(rxp_t* r) {
    rxw_t* w = r->w;
    int ere = (w->flags & REG_EXTENDED) != 0;
    for (;;) {
        const char* p = r->p;
        if (!*p || (ere && (*p == '|' || *p == ')')) ||
            (!ere && p[0] == '\\' && p[1] == ')')) return;
        int start = w->nins;
        rx_atom(r);
        if (r->bad) return;
        p = r->p;
        int rep = 0;
        if (*p == '*') { rep = '*'; p++; }
        else if (ere && (*p == '+' || *p == '?')) { rep = *p; p++; }
        if (rep && w->nins > start) {
            if (rep == '+') rx_put(w, RI_SPLIT, start);
            else rx_insert(w, start, RI_SPLIT, w->nins + 1, 1);
        }
        r->p = p;
    }
}

static void rx_parse_alt(rxp_t* r) {
    rxw_t* w = r->w;
    int ere = (w->flags & REG_EXTENDED) != 0;
    int jmpbuf[32];
    int njmp = 0;
    for (;;) {
        int es = w->nins;
        rx_branch(r);
        if (r->bad) return;
        if (!ere || *r->p != '|') break;
        r->p++;
        rx_insert(w, es, RI_SPLIT, 0, 0);
        int jmp_at = w->nins;
        rx_put(w, RI_JMP, 0);
        rx_patch(w, es, jmp_at + 1);
        if (njmp < 32) jmpbuf[njmp++] = jmp_at;
    }
    for (int i = 0; i < njmp; i++) rx_patch(w, jmpbuf[i], w->nins);
}

int regcomp(regex_t* re, const char* pat, int flags) {
    if (!re || !pat) return REG_BADPAT;
    memset(re, 0, sizeof(*re));
    rxw_t w;
    memset(&w, 0, sizeof(w));
    w.flags = flags;
    rxp_t r = { pat, &w, 0 };
    rx_put(&w, RI_SAVE, 0);
    rx_parse_alt(&r);
    rx_put(&w, RI_SAVE, 1);
    rx_put(&w, RI_MATCH, 0);
    if (r.bad || *r.p || !w.ins) { free(w.ins); return REG_BADPAT; }
    re->ins = w.ins; re->nins = w.nins;
    re->nsub = w.nsub + 1; re->flags = flags;
    return REG_OK;
}

// ---- Pike VM ----
typedef struct { int pc; int* sv; } rxt_t;

static void rx_add(const regex_t* re, rxt_t* list, int* nl_, int* seen, int gen,
                   int pc, int* sv, int pos, const char* s, int eflags) {
    struct { int pc; int* sv; } st[64];
    int nst = 0;
    int nsv = re->nsub * 2;
    st[nst].pc = pc; st[nst].sv = sv; nst++;
    while (nst > 0) {
        nst--;
        int cpc = st[nst].pc;
        int* csv = st[nst].sv;
        if (cpc < 0 || cpc >= re->nins || seen[cpc] == gen) { free(csv); continue; }
        seen[cpc] = gen;
        int op = re->ins[cpc] & 0xFF, arg = re->ins[cpc] >> 8;
        int nxt = cpc + 1;
        if (op == RI_JMP) nxt = arg;
        else if (op == RI_SPLIT) {
            int* sv2 = (int*)malloc((uint32_t)nsv * sizeof(int));
            if (sv2) memcpy(sv2, csv, (uint32_t)nsv * sizeof(int));
            if (sv2 && nst < 63) { st[nst].pc = arg; st[nst].sv = sv2; nst++; }
            else free(sv2);
        }
        else if (op == RI_SAVE) { if (arg < nsv) csv[arg] = pos; }
        else if (op == RI_BOL) {
            int ok = (pos == 0 && !(eflags & REG_NOTBOL)) ||
                     ((re->flags & REG_NEWLINE) && pos > 0 && s[pos - 1] == '\n');
            if (!ok) { free(csv); continue; }
        }
        else if (op == RI_EOL) {
            int ok = (s[pos] == 0 && !(eflags & REG_NOTEOL)) ||
                     ((re->flags & REG_NEWLINE) && s[pos] == '\n');
            if (!ok) { free(csv); continue; }
        }
        else { list[*nl_].pc = cpc; list[*nl_].sv = csv; (*nl_)++; continue; }
        if (nst < 63) { st[nst].pc = nxt; st[nst].sv = csv; nst++; }
        else free(csv);
    }
}

int regexec_vm(const regex_t* re, const char* s, int eflags, int* out) {
    int nsv = re->nsub * 2;
    int n = re->nins;
    rxt_t* cl = (rxt_t*)calloc((uint32_t)n + 2, sizeof(rxt_t));
    rxt_t* nx = (rxt_t*)calloc((uint32_t)n + 2, sizeof(rxt_t));
    int* seen = (int*)calloc((uint32_t)n + 2, sizeof(int));
    int* best = (int*)calloc((uint32_t)nsv, sizeof(int));
    if (!cl || !nx || !seen || !best) {
        free(cl); free(nx); free(seen); free(best); return 0;
    }
    int icase = re->flags & REG_ICASE;
    int best_start = -1, best_end = -1;
    int gen = 0;
    int ncl = 0;
    for (int i = 0; i < nsv; i++) { out[i] = -1; best[i] = -1; }
    for (int pos = 0;; pos++) {
        int c = (unsigned char)s[pos];
        gen++;
        if (best_start < 0) {
            int* sv = (int*)calloc((uint32_t)nsv, sizeof(int));
            for (int i = 0; i < nsv; i++) sv[i] = -1;
            rx_add(re, cl, &ncl, seen, gen, 0, sv, pos, s, eflags);
        }
        int nnx = 0;
        for (int t = 0; t < ncl; t++) {
            int pc = cl[t].pc;
            int* sv = cl[t].sv;
            int op = re->ins[pc] & 0xFF, arg = re->ins[pc] >> 8;
            int hit = 0, adv = pc + 1;
            if (op == RI_CHAR) {
                int m = arg & 0xFF;
                int cc = c;
                if (icase) {
                    if (m >= 'A' && m <= 'Z') m += 32;
                    if (cc >= 'A' && cc <= 'Z') cc += 32;
                }
                hit = (c != 0 && cc == m);
            } else if (op == RI_ANY) {
                hit = (c != 0 && !((re->flags & REG_NEWLINE) && c == '\n'));
            } else if (op == RI_CLASS) {
                if (arg & 0x80) {
                    hit = rx_cclass_hit((arg >> 2) & 0x3F, (arg >> 1) & 1, c);
                } else {
                    int inv = c ? ((re->ins[pc + 1 + (c >> 4)] >> (c & 15)) & 1) : 0;
                    hit = (c != 0) && ((inv != 0) != ((arg & 1) != 0));
                    adv = pc + 17;
                }
            } else if (op == RI_MATCH) {
                if (sv[0] >= 0 &&
                    (best_start < 0 || sv[0] < best_start ||
                     (sv[0] == best_start && pos > best_end))) {
                    best_start = sv[0]; best_end = pos;
                    memcpy(best, sv, (uint32_t)nsv * sizeof(int));
                    best[1] = pos;
                }
                hit = -2;
            }
            if (hit == -2) { free(sv); continue; }
            if (hit) rx_add(re, nx, &nnx, seen, gen + 1, adv, sv, pos + 1, s, eflags);
            else free(sv);
        }
        {
            rxt_t* tmp = cl; cl = nx; nx = tmp;
            ncl = nnx;
        }
        if (c == 0) break;
        if (ncl == 0 && best_start >= 0) break;
    }
    for (int t = 0; t < ncl; t++) free(cl[t].sv);
    free(cl); free(nx); free(seen);
    if (best_start >= 0) { memcpy(out, best, (uint32_t)nsv * sizeof(int)); free(best); return 1; }
    free(best);
    return 0;
}

int regexec(const regex_t* re, const char* str, size_t nmatch, regmatch_t pmatch[], int eflags) {
    if (!re || !re->ins || !str) return REG_BADPAT;
    int nsv = re->nsub * 2;
    int* sv = (int*)calloc((uint32_t)nsv, sizeof(int));
    if (!sv) return REG_ESPACE;
    int rc = regexec_vm(re, str, eflags, sv);
    if (rc == 1 && pmatch && nmatch) {
        for (unsigned i = 0; i < nmatch && i < (unsigned)re->nsub; i++) {
            pmatch[i].rm_so = sv[i * 2];
            pmatch[i].rm_eo = sv[i * 2 + 1];
        }
    }
    free(sv);
    return rc ? REG_OK : REG_NOMATCH;
}

void regfree(regex_t* re) {
    if (!re) return;
    free(re->ins);
    re->ins = 0; re->nins = 0; re->nsub = 0;
}

size_t regerror(int code, const regex_t* re, char* buf, size_t n) {
    (void)re;
    const char* msg;
    switch (code) {
        case REG_OK:      msg = "success"; break;
        case REG_NOMATCH: msg = "no match"; break;
        case REG_BADPAT:  msg = "invalid regular expression"; break;
        case REG_ESPACE:  msg = "out of memory"; break;
        case REG_ENOSYS:  msg = "unsupported"; break;
        default:          msg = "unknown error"; break;
    }
    unsigned len = strlen(msg) + 1;
    if (buf && n) {
        unsigned c = len < n ? len : n;
        memcpy(buf, msg, c);
        buf[c - 1] = 0;
    }
    return len;
}

/* Single-threaded stdio locking stubs (Nim generated code calls these) */
void flockfile(FILE* f) { (void)f; }
void funlockfile(FILE* f) { (void)f; }
