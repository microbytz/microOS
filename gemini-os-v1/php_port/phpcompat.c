/* phpcompat.c - gemini platform glue for PHP 8.4.
 *
 * Provides the libc functions PHP expects but gemlibc lacks. Everything
 * here is additive; php_config.h only enables code paths we can satisfy.
 *
 * Sections:
 *   - wide/multibyte string ops (same impls as the CPython port)
 *   - mmap family backed by malloc (no kernel mmap on gemini)
 *   - entropy (no getrandom/arc4random; rdtsc-mixed like CPython's)
 *   - missing string/memory helpers
 *   - time helpers
 *   - network stubs (socket layer is partial in gemlibc)
 *   - resource/process stubs
 *   - stdio position helpers
 */

#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <wchar.h>
#include <locale.h>

/* ================================================================== */
/* wide string functions (gemlibc declares, does not implement)        */
/* ================================================================== */

int wcscmp(const wchar_t* a, const wchar_t* b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)*a - (int)*b;
}
int wcsncmp(const wchar_t* a, const wchar_t* b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i] || !a[i]) return (int)a[i] - (int)b[i];
    }
    return 0;
}
size_t wcslen(const wchar_t* s) { size_t n = 0; while (s[n]) n++; return n; }
wchar_t* wcscpy(wchar_t* d, const wchar_t* s) {
    wchar_t* r = d; while ((*d++ = *s++)) {} return r;
}
wchar_t* wcsncpy(wchar_t* d, const wchar_t* s, size_t n) {
    wchar_t* r = d;
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return r;
}
wchar_t* wcscat(wchar_t* d, const wchar_t* s) {
    wchar_t* r = d;
    while (*d) d++;
    while ((*d++ = *s++)) {}
    return r;
}
wchar_t* wcsncat(wchar_t* d, const wchar_t* s, size_t n) {
    wchar_t* r = d;
    while (*d) d++;
    size_t i = 0;
    for (; i < n && s[i]; i++) *d++ = s[i];
    *d = 0;
    return r;
}
wchar_t* wcschr(const wchar_t* s, wchar_t c) {
    while (*s) { if (*s == c) return (wchar_t*)s; s++; }
    return c == 0 ? (wchar_t*)s : 0;
}
wchar_t* wcsrchr(const wchar_t* s, wchar_t c) {
    const wchar_t* last = 0;
    for (; *s; s++) if (*s == c) last = s;
    if (c == 0) { while (*s) s++; return (wchar_t*)s; }
    return (wchar_t*)last;
}
wchar_t* wcsstr(const wchar_t* h, const wchar_t* n) {
    if (!*n) return (wchar_t*)h;
    for (; *h; h++) {
        const wchar_t* a = h; const wchar_t* b = n;
        while (*a && *b && *a == *b) { a++; b++; }
        if (!*b) return (wchar_t*)h;
    }
    return 0;
}
wchar_t* wcstok(wchar_t* s, const wchar_t* delim, wchar_t** ptr) {
    if (!s) s = *ptr;
    if (!s) return 0;
    while (*s && wcschr(delim, *s)) s++;
    if (!*s) { *ptr = s; return 0; }
    wchar_t* start = s;
    while (*s && !wcschr(delim, *s)) s++;
    if (*s) { *s = 0; s++; }
    *ptr = s;
    return start;
}
wchar_t* wmemcpy(wchar_t* d, const wchar_t* s, size_t n) {
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return d;
}
wchar_t* wmemmove(wchar_t* d, const wchar_t* s, size_t n) {
    if (d < s) for (size_t i = 0; i < n; i++) d[i] = s[i];
    else for (size_t i = n; i-- > 0;) d[i] = s[i];
    return d;
}
wchar_t* wmemset(wchar_t* d, wchar_t c, size_t n) {
    for (size_t i = 0; i < n; i++) d[i] = c;
    return d;
}
int wmemcmp(const wchar_t* a, const wchar_t* b, size_t n) {
    for (size_t i = 0; i < n; i++) if (a[i] != b[i]) return (int)a[i] - (int)b[i];
    return 0;
}
wchar_t* wmemchr(const wchar_t* s, wchar_t c, size_t n) {
    for (size_t i = 0; i < n; i++) if (s[i] == c) return (wchar_t*)(s + i);
    return 0;
}
int wcscasecmp(const wchar_t* a, const wchar_t* b) {
    while (*a && *b) {
        wchar_t ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return (int)ca - (int)cb;
        a++; b++;
    }
    return (int)*a - (int)*b;
}
int wcsncasecmp(const wchar_t* a, const wchar_t* b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        wchar_t ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return (int)ca - (int)cb;
        if (!ca) return 0;
    }
    return 0;
}
double wcstod(const wchar_t* s, wchar_t** end) {
    char buf[64];
    size_t i = 0;
    while (i < 63 && s[i] && s[i] < 128) { buf[i] = (char)s[i]; i++; }
    buf[i] = 0;
    char* e = 0;
    double v = strtod(buf, &e);
    if (end) *end = (wchar_t*)(s + (e ? e - buf : 0));
    return v;
}
float wcstof(const wchar_t* s, wchar_t** end) { return (float)wcstod(s, end); }
long double wcstold(const wchar_t* s, wchar_t** end) { return wcstod(s, end); }
long wcstol(const wchar_t* s, wchar_t** end, int base) {
    char buf[64];
    size_t i = 0;
    while (i < 63 && s[i] && s[i] < 128) { buf[i] = (char)s[i]; i++; }
    buf[i] = 0;
    char* e = 0;
    long v = strtol(buf, &e, base);
    if (end) *end = (wchar_t*)(s + (e ? e - buf : 0));
    return v;
}
unsigned long wcstoul(const wchar_t* s, wchar_t** end, int base) {
    return (unsigned long)wcstol(s, end, base);
}
long long wcstoll(const wchar_t* s, wchar_t** end, int base) {
    return (long long)wcstol(s, end, base);
}
unsigned long long wcstoull(const wchar_t* s, wchar_t** end, int base) {
    return (unsigned long long)wcstol(s, end, base);
}
size_t wcsftime(wchar_t* s, size_t max, const wchar_t* fmt, const struct tm* t) {
    char cf[128], out[256];
    size_t i = 0;
    while (i < 127 && fmt[i] && fmt[i] < 128) { cf[i] = (char)fmt[i]; i++; }
    cf[i] = 0;
    size_t n = strftime(out, sizeof out, cf, t);
    size_t j = 0;
    for (; j < n && j + 1 < max; j++) s[j] = (wchar_t)(unsigned char)out[j];
    s[j] = 0;
    return j;
}
size_t wcstombs(char* d, const wchar_t* s, size_t n) {
    size_t i = 0;
    for (; i < n && s[i]; i++) {
        d[i] = s[i] < 128 ? (char)s[i] : '?';
    }
    if (i < n) d[i] = 0;
    return i;
}
size_t mbstowcs(wchar_t* d, const char* s, size_t n) {
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = (wchar_t)(unsigned char)s[i];
    if (i < n) d[i] = 0;
    return i;
}
int wctomb(char* s, wchar_t c) {
    if (!s) return 0;
    s[0] = c < 128 ? (char)c : '?';
    return 1;
}
int mbtowc(wchar_t* d, const char* s, size_t n) {
    if (!s) return 0;
    if (n == 0) return -1;
    if (!s[0]) { if (d) *d = 0; return 0; }
    if (d) *d = (wchar_t)(unsigned char)s[0];
    return 1;
}
size_t mbrtowc(wchar_t* d, const char* s, size_t n, void* st) {
    (void)st;
    return (size_t)mbtowc(d, s, n);
}
size_t wcrtomb(char* s, wchar_t c, void* st) {
    (void)st;
    return (size_t)wctomb(s, c);
}
int wcwidth(wchar_t c) { return c ? 1 : 0; }
int wcswidth(const wchar_t* s, size_t n) {
    int w = 0;
    for (size_t i = 0; i < n && s[i]; i++) w++;
    return w;
}
size_t wcsxfrm(wchar_t* d, const wchar_t* s, size_t n) {
    size_t len = wcslen(s);
    size_t i = 0;
    for (; i + 1 < n && s[i]; i++) d[i] = s[i];
    if (n) d[i] = 0;
    return len;
}
int wcscoll(const wchar_t* a, const wchar_t* b) { return wcscmp(a, b); }
int wcscoll_l(const wchar_t* a, const wchar_t* b, void* l) {
    (void)l; return wcscmp(a, b);
}
int swprintf(wchar_t* s, size_t n, const wchar_t* fmt, ...) {
    (void)s; (void)n; (void)fmt;
    return -1;
}
int vswprintf(wchar_t* s, size_t n, const wchar_t* fmt, va_list ap) {
    (void)s; (void)n; (void)fmt; (void)ap;
    return -1;
}

/* ================================================================== */
/* mmap family: no kernel mmap on gemini. malloc-backed.               */
/* munmap/mprotect/madvise/mremap are no-ops or simple wrappers.       */
/* ================================================================== */

#ifndef PROT_READ
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define PROT_NONE 0
#endif
#ifndef MAP_PRIVATE
#define MAP_PRIVATE 1
#define MAP_SHARED 2
#define MAP_ANONYMOUS 0x20
#define MAP_FAILED ((void*)-1)
#endif
#ifndef MAP_FIXED
#define MAP_FIXED 0x10
#endif
#ifndef MS_ASYNC
#define MS_ASYNC 1
#define MS_SYNC 2
#define MS_INVALIDATE 4
#endif
#ifndef MADV_NORMAL
#define MADV_NORMAL 0
#define MADV_RANDOM 1
#define MADV_SEQUENTIAL 2
#define MADV_WILLNEED 3
#define MADV_DONTNEED 4
#endif
#ifndef MREMAP_MAYMOVE
#define MREMAP_MAYMOVE 1
#define MREMAP_FIXED 2
#endif

void* mmap(void* addr, size_t len, int prot, int flags, int fd, off_t offset) {
    (void)prot; (void)flags; (void)fd; (void)offset;
    if (addr && !(flags & MAP_FIXED)) {
        /* can't honor a requested address; just allocate */
    }
    if (len == 0) { errno = EINVAL; return MAP_FAILED; }
    /* over-allocate for alignment */
    void* p = malloc(len + 16);
    if (!p) { errno = ENOMEM; return MAP_FAILED; }
    /* page-align-ish: return 16-aligned */
    uintptr_t v = ((uintptr_t)p + 15) & ~(uintptr_t)15;
    return (void*)v;
}
int munmap(void* addr, size_t len) {
    (void)addr; (void)len;
    /* can't free safely (offset into malloc chunk unknown); leak */
    return 0;
}
int mprotect(void* addr, size_t len, int prot) {
    (void)addr; (void)len; (void)prot;
    return 0;
}
void* mremap(void* old_address, size_t old_size, size_t new_size, int flags, ...) {
    (void)flags;
    (void)old_address; (void)old_size;
    void* p = malloc(new_size ? new_size : 1);
    return p ? p : MAP_FAILED;
}
int madvise(void* addr, size_t len, int advice) {
    (void)addr; (void)len; (void)advice;
    return 0;
}
int getpagesize(void) { return 4096; }
#ifndef ENAMETOOLONG
#define ENAMETOOLONG 2
#endif
#ifndef ENOPROTOOPT
#define ENOPROTOOPT 92
#endif

/* ================================================================== */
/* entropy: no getrandom/arc4random. rdtsc + tick mix (not crypto).    */
/* ================================================================== */

static void gem_rand_fill(unsigned char* p, size_t len) {
    static unsigned acc = 0;
    unsigned t;
    __asm__ volatile("rdtsc" : "=a"(t) :: "edx");
    acc ^= t;
    acc ^= (unsigned)(uintptr_t)p;
    acc = acc * 1103515245u + 12345u;
    for (size_t i = 0; i < len; i++) {
        __asm__ volatile("rdtsc" : "=a"(t) :: "edx");
        acc ^= t + (unsigned)(i * 2654435761u);
        acc = acc * 1103515245u + 12345u;
        acc ^= acc >> 16;
        p[i] = (unsigned char)acc;
    }
}
int getentropy(void* buf, size_t len) {
    gem_rand_fill((unsigned char*)buf, len);
    return 0;
}
ssize_t getrandom(void* buf, size_t len, unsigned flags) {
    (void)flags;
    gem_rand_fill((unsigned char*)buf, len);
    return (ssize_t)len;
}
void arc4random_buf(void* buf, size_t len) {
    gem_rand_fill((unsigned char*)buf, len);
}
unsigned arc4random(void) {
    unsigned v;
    arc4random_buf(&v, sizeof v);
    return v;
}

/* ================================================================== */
/* missing string/memory helpers                                       */
/* ================================================================== */

size_t strnlen(const char* s, size_t n) {
    size_t i = 0;
    while (i < n && s[i]) i++;
    return i;
}
char* strndup(const char* s, size_t n) {
    size_t len = strnlen(s, n);
    char* p = (char*)malloc(len + 1);
    if (!p) return 0;
    memcpy(p, s, len);
    p[len] = 0;
    return p;
}
char* strsep(char** sp, const char* delim) {
    if (!sp || !*sp) return 0;
    char* s = *sp;
    char* p = strpbrk(s, delim);
    if (p) { *p = 0; *sp = p + 1; }
    else { *sp = 0; }
    return s;
}
char* strtok_r(char* s, const char* delim, char** saveptr) {
    if (!s) s = *saveptr;
    if (!s) return 0;
    while (*s && strchr(delim, *s)) s++;
    if (!*s) { *saveptr = s; return 0; }
    char* start = s;
    while (*s && !strchr(delim, *s)) s++;
    if (*s) { *s = 0; s++; }
    *saveptr = s;
    return start;
}
void* memmem(const void* haystack, size_t hs_len,
             const void* needle, size_t ne_len) {
    if (ne_len == 0) return (void*)haystack;
    if (ne_len > hs_len) return 0;
    const unsigned char* h = (const unsigned char*)haystack;
    const unsigned char* n = (const unsigned char*)needle;
    for (size_t i = 0; i + ne_len <= hs_len; i++) {
        if (h[i] == n[0] && memcmp(h + i, n, ne_len) == 0)
            return (void*)(h + i);
    }
    return 0;
}
void* memrchr(const void* s, int c, size_t n) {
    const unsigned char* p = (const unsigned char*)s;
    for (size_t i = n; i-- > 0;) {
        if (p[i] == (unsigned char)c) return (void*)(p + i);
    }
    return 0;
}
void* mempcpy(void* d, const void* s, size_t n) {
    memcpy(d, s, n);
    return (char*)d + n;
}
void explicit_memset(void* s, int c, size_t n) {
    volatile unsigned char* p = (volatile unsigned char*)s;
    while (n--) *p++ = (unsigned char)c;
}
void explicit_bzero(void* s, size_t n) {
    volatile unsigned char* p = (volatile unsigned char*)s;
    while (n--) *p++ = 0;
}
int asprintf(char** strp, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    /* try growing buffer */
    size_t cap = 128;
    char* buf = 0;
    for (;;) {
        buf = (char*)realloc(buf, cap);
        va_list aq;
        va_copy(aq, ap);
        int r = vsnprintf(buf, cap, fmt, aq);
        va_end(aq);
        if (r >= 0 && (size_t)r < cap) {
            va_end(ap);
            *strp = buf;
            return r;
        }
        if (r < 0) { va_end(ap); free(buf); return -1; }
        cap = (size_t)r + 1;
    }
}
int vasprintf(char** strp, const char* fmt, va_list ap) {
    va_list aq;
    va_copy(aq, ap);
    size_t cap = 128;
    char* buf = 0;
    for (;;) {
        buf = (char*)realloc(buf, cap);
        va_list ar;
        va_copy(ar, aq);
        int r = vsnprintf(buf, cap, fmt, ar);
        va_end(ar);
        if (r >= 0 && (size_t)r < cap) {
            va_end(aq);
            *strp = buf;
            return r;
        }
        if (r < 0) { va_end(aq); free(buf); return -1; }
        cap = (size_t)r + 1;
    }
}

/* ================================================================== */
/* stdio position helpers (gemlibc has fseek/ftell only)               */
/* ================================================================== */

int fseeko(FILE* f, off_t off, int whence) {
    return fseek(f, (long)off, whence);
}
off_t ftello(FILE* f) {
    return (off_t)ftell(f);
}

/* ================================================================== */
/* time helpers                                                        */
/* ================================================================== */

int clock_gettime(int clk, struct timespec* ts) {
    (void)clk;
    time_t t = time(0);
    ts->tv_sec = t;
    ts->tv_nsec = 0;
    return 0;
}
int clock_getres(int clk, struct timespec* res) {
    (void)clk;
    if (res) { res->tv_sec = 0; res->tv_nsec = 20000000L; }
    return 0;
}
char* nl_langinfo(int item) {
    if (item == 1) return "UTF-8";   /* CODESET */
    return "";
}
double nextafter(double x, double y) {
    return __builtin_nextafter(x, y);
}
float nextafterf(float x, float y) {
    return __builtin_nextafterf(x, y);
}
long double nextafterl(long double x, long double y) {
    return __builtin_nextafterl(x, y);
}
/* utime/utimes live in libc.c now. */

/* ================================================================== */
/* network stubs: gemlibc has raw sockets but no name/address helpers  */
/* ================================================================== */

/* gethostname lives in libc.c now. */
struct hostent* gethostbyname_r(const char* name, struct hostent* ret,
                                char* buf, size_t buflen, int* result) {
    (void)name; (void)ret; (void)buf; (void)buflen;
    *result = -1;
    return 0;
}
int getaddrinfo(const char* node, const char* service,
                const void* hints, void** res) {
    (void)node; (void)service; (void)hints; (void)res;
    return -2; /* EAI_NONAME-ish */
}
void freeaddrinfo(void* res) { (void)res; }
int getnameinfo(const void* sa, unsigned int salen, char* host,
                unsigned int hostlen, char* serv, unsigned int servlen, int flags) {
    (void)sa; (void)salen; (void)host; (void)hostlen;
    (void)serv; (void)servlen; (void)flags;
    return -1;
}
const char* gai_strerror(int errcode) { (void)errcode; return "name error"; }
/* hstrerror lives in libc.c */
/* inet_pton/inet_ntop/socketpair/getsockopt live in libc.c now. */
struct protoent* getprotobyname(const char* name) { (void)name; return 0; }
struct protoent* getprotobynumber(int proto) { (void)proto; return 0; }
struct servent* getservbyname(const char* name, const char* proto) {
    (void)name; (void)proto; return 0;
}
struct servent* getservbyport(int port, const char* proto) {
    (void)port; (void)proto; return 0;
}
int res_init(void) { return 0; }

/* ================================================================== */
/* resource / process stubs                                            */
/* ================================================================== */

int getrlimit(int resource, struct rlimit* rlim) {
    (void)resource;
    rlim->rlim_cur = rlim->rlim_max = 0x7fffffffUL;
    return 0;
}
int setrlimit(int resource, const struct rlimit* rlim) { (void)resource; (void)rlim; return 0; }
int getrusage(int who, struct rusage* usage) {
    (void)who;
    if (usage) { usage->ru_utime = 0; usage->ru_stime = 0; }
    return 0;
}
int getpriority(int which, int who) { (void)which; (void)who; return 0; }
int setpriority(int which, int who, int prio) {
    (void)which; (void)who; (void)prio; return 0;
}
int nice(int inc) { (void)inc; return 0; }
pid_t getsid(pid_t pid) { (void)pid; return getpid(); }
pid_t setsid(void) { return getpid(); }
int seteuid(uid_t euid) { (void)euid; return 0; }
int setegid(gid_t egid) { (void)egid; return 0; }
int setuid(uid_t uid) { (void)uid; return 0; }
int setgid(gid_t gid) { (void)gid; return 0; }
int setreuid(uid_t ruid, uid_t euid) { (void)ruid; (void)euid; return 0; }
int setregid(gid_t rgid, gid_t egid) { (void)rgid; (void)egid; return 0; }
int initgroups(const char* user, gid_t group) {
    (void)user; (void)group; return 0;
}
char* getlogin(void) { return (char*)"user"; }
char* ctermid(char* s) {
    if (s) strcpy(s, "/dev/tty");
    return s;
}
int ttyname_r(int fd, char* buf, size_t buflen) {
    (void)fd;
    const char* t = "/dev/tty";
    if (strlen(t) + 1 > buflen) return -1;
    strcpy(buf, t);
    return 0;
}
char* ttyname(int fd) { (void)fd; return (char*)"/dev/tty"; }

/* ================================================================== */
/* filesystem stubs                                                   */
/* ================================================================== */

char* mkdtemp(char* tmpl) {
    /* minimal: append pid suffix */
    static int seq = 0;
    char buf[64];
    snprintf(buf, sizeof buf, "%s%d", tmpl, (int)getpid() * 100 + (seq++));
    strcpy(tmpl, buf);
    return mkdir(tmpl, 0700) == 0 ? tmpl : 0;
}
char* tempnam(const char* dir, const char* pfx) {
    static char buf[64];
    static int seq = 0;
    const char* d = dir ? dir : "/tmp";
    snprintf(buf, sizeof buf, "%s/%s%d", d, pfx ? pfx : "tmp", seq++);
    return buf;
}
int mkfifo(const char* path, mode_t mode) {
    (void)path; (void)mode;
    errno = ENOSYS;
    return -1;
}
int mknod(const char* path, mode_t mode, dev_t dev) {
    (void)path; (void)mode; (void)dev;
    errno = ENOSYS;
    return -1;
}
int statfs(const char* path, void* buf) { (void)path; (void)buf; return -1; }
int fstatfs(int fd, void* buf) { (void)fd; (void)buf; return -1; }
int statvfs(const char* path, void* buf) { (void)path; (void)buf; return -1; }
int fstatvfs(int fd, void* buf) { (void)fd; (void)buf; return -1; }
long pathconf(const char* path, int name) {
    (void)path; (void)name;
    return 0;
}
long fpathconf(int fd, int name) {
    (void)fd; (void)name;
    return 0;
}
int getloadavg(double loadavg[], int nelem) {
    (void)loadavg; (void)nelem;
    return 0;
}
/* chown/lchown live in libc.c now. */
int fchown(int fd, uid_t owner, gid_t group) {
    (void)fd; (void)owner; (void)group;
    return 0;
}
int fchdir(int fd) { (void)fd; return 0; }
int faccessat(int dirfd, const char* path, int mode, int flags) {
    (void)dirfd; (void)path; (void)mode; (void)flags;
    return access(path, mode);
}
char* getwd(char* buf) { return getcwd(buf, 1024); }

/* ================================================================== */
/* scandir family: PHP has its own php_scandir, but dir.c may call     */
/* these directly in some paths. Provide simple wrappers.              */
/* ================================================================== */

int alphasort(const void* a, const void* b) {
    const struct dirent* const* da = (const struct dirent* const*)a;
    const struct dirent* const* db = (const struct dirent* const*)b;
    return strcmp((*da)->d_name, (*db)->d_name);
}
int scandir(const char* dirp, struct dirent*** namelist,
            int (*filter)(const struct dirent*),
            int (*compar)(const struct dirent**, const struct dirent**)) {
    DIR* d = opendir(dirp);
    if (!d) { errno = ENOENT; return -1; }
    int cap = 16, n = 0;
    struct dirent** list = (struct dirent**)malloc(cap * sizeof(*list));
    if (!list) { closedir(d); return -1; }
    struct dirent* e;
    while ((e = readdir(d)) != 0) {
        if (filter && !filter(e)) continue;
        if (n == cap) {
            cap *= 2;
            struct dirent** nl = (struct dirent**)realloc(list, cap * sizeof(*list));
            if (!nl) { free(list); closedir(d); return -1; }
            list = nl;
        }
        /* dirent copies: d_name is inline in our struct, malloc a copy */
        struct dirent* c = (struct dirent*)malloc(sizeof(struct dirent));
        if (!c) { free(list); closedir(d); return -1; }
        memcpy(c, e, sizeof(struct dirent));
        list[n++] = c;
    }
    closedir(d);
    if (compar) {
        /* simple insertion sort via compar on dirent** elements */
        for (int i = 1; i < n; i++) {
            struct dirent* v = list[i];
            int j = i - 1;
            while (j >= 0 && compar((const struct dirent**)&list[j], (const struct dirent**)&v) > 0) {
                list[j + 1] = list[j];
                j--;
            }
            list[j + 1] = v;
        }
    }
    list[n] = 0;
    *namelist = list;
    return n;
}

/* ================================================================== */
/* pthread stubs: non-ZTS build shouldn't reach these, but provide     */
/* no-op implementations in case some core path references them.       */
/* ================================================================== */

int pthread_mutex_init(void* mutex, const void* attr) {
    (void)attr;
    memset(mutex, 0, 32);
    return 0;
}
int pthread_mutex_lock(void* mutex) { (void)mutex; return 0; }
int pthread_mutex_unlock(void* mutex) { (void)mutex; return 0; }
int pthread_mutex_trylock(void* mutex) { (void)mutex; return 0; }
int pthread_mutex_destroy(void* mutex) { (void)mutex; return 0; }
int pthread_cond_init(void* cond, const void* attr) {
    (void)attr;
    memset(cond, 0, 32);
    return 0;
}
int pthread_cond_wait(void* cond, void* mutex) {
    (void)cond; (void)mutex;
    return 0;
}
int pthread_cond_signal(void* cond) { (void)cond; return 0; }
int pthread_cond_broadcast(void* cond) { (void)cond; return 0; }
int pthread_cond_destroy(void* cond) { (void)cond; return 0; }
int pthread_once(void* once_control, void (*init_routine)(void)) {
    static int done = 0;
    if (!done) { done = 1; init_routine(); }
    (void)once_control;
    return 0;
}
int pthread_key_create(unsigned* key, void (*destructor)(void*)) {
    static unsigned next = 1;
    (void)destructor;
    *key = next++;
    return 0;
}
int pthread_key_delete(unsigned key) { (void)key; return 0; }
void* pthread_getspecific(unsigned key) { (void)key; return 0; }
int pthread_setspecific(unsigned key, const void* value) {
    (void)key; (void)value;
    return 0;
}
int pthread_attr_init(void* attr) { (void)attr; return 0; }
int pthread_attr_destroy(void* attr) { (void)attr; return 0; }
int pthread_attr_setstacksize(void* attr, size_t size) {
    (void)attr; (void)size;
    return 0;
}
int pthread_attr_getstacksize(const void* attr, size_t* size) {
    (void)attr;
    if (size) *size = 0;
    return 0;
}
int pthread_self(void) { return (int)getpid(); }
int pthread_equal(int t1, int t2) { return t1 == t2; }
int pthread_cancel(int thread) { (void)thread; return 0; }
int pthread_kill(int thread, int sig) { (void)thread; (void)sig; return 0; }
int pthread_sigmask(int how, const void* set, void* oldset) {
    (void)how; (void)set; (void)oldset;
    return 0;
}

/* ================================================================== */
/* misc                                                                */
/* ================================================================== */

int getitimer(int which, void* value) { (void)which; (void)value; return 0; }
int setitimer(int which, const void* value, void* ovalue) {
    (void)which; (void)value; (void)ovalue;
    return 0;
}
char* strptime(const char* buf, const char* format, struct tm* tm) {
    (void)buf; (void)format; (void)tm;
    return 0;
}
int wordexp(const char* words, void* p, int flags) {
    (void)words; (void)p; (void)flags;
    return -1;
}
void wordfree(void* p) { (void)p; }
int symlinkat(const char* target, int dirfd, const char* linkpath) {
    (void)dirfd;
    return symlink(target, linkpath);
}
int linkat(int olddirfd, const char* oldpath,
           int newdirfd, const char* newpath, int flags) {
    (void)olddirfd; (void)newdirfd; (void)flags;
    return link(oldpath, newpath);
}
ssize_t getrandom(void* buf, size_t buflen, unsigned int flags);
int getentropy(void* buffer, size_t length);
void arc4random_buf(void* buf, size_t n);
unsigned arc4random(void);
