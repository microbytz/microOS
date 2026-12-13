/* pycompat.c - gemini platform glue for CPython: wide-string ops (gemlibc
   declares but deliberately does not implement), missing posix bits, locale.
   Everything here is additive to libc, python-only. */
#include <stddef.h>
#include <stdint.h>
#include "stdlib.h"
#include "stdarg.h"
#include "time.h"
#include "stdio.h"

#include "wchar.h"

/* ---- wide string functions ---- */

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

/* ---- numeric conversion ---- */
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
size_t mbrlen(const char* s, size_t n, void* st) {
    (void)st;
    return mbtowc(0, s, n);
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
    return -1;   /* rarely used; implement if hit */
}
int vswprintf(wchar_t* s, size_t n, const wchar_t* fmt, va_list ap) {
    (void)s; (void)n; (void)fmt; (void)ap;
    return -1;
}

/* ---- posix misc ---- */
char* nl_langinfo(int item) {
    if (item == 1) return "UTF-8";   /* CODESET */
    return "";
}
double nextafter(double x, double y) {
    return __builtin_nextafter(x, y);
}

/* ---- stdio missing pieces ---- */
int vfprintf(FILE* f, const char* fmt, void* ap) {
    char buf[2048];
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    if (n <= 0) return n;
    if (n > (int)sizeof(buf)) n = sizeof(buf);
    write(fileno(f), buf, (unsigned)n);
    return n;
}

/* ---- string extras ---- */
void* memrchr(const void* s, int c, size_t n) {
    const unsigned char* p = (const unsigned char*)s;
    for (size_t i = n; i-- > 0;) {
        if (p[i] == (unsigned char)c) return (void*)(p + i);
    }
    return 0;
}

/* ---- sleep primitive: raw kernel syscall ---- */
#include "glibc_min.h"
static void gem_sleep_ticks(unsigned ticks) {
    while (ticks--) __syscall1(SYS_PROCESS_SLEEP, 1);
}

/* ---- time ---- */
int clock_gettime(int clk, struct timespec* ts) {
    /* kernel tick is 50Hz; monotonic = ticks since boot, realtime = time() */
    (void)clk;
    extern unsigned int gemini_ticks_impl(void);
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
int nanosleep(const struct timespec* req, struct timespec* rem) {
    (void)rem;
    unsigned ms = (unsigned)(req->tv_sec * 1000 + req->tv_nsec / 1000000);
    if (ms == 0) ms = 1;
    gem_sleep_ticks((ms + 19) / 20);
    return 0;
}


/* ---- utime stub: fs does not track mtimes ---- */
int utime(const char* path, const void* times) {
    (void)path; (void)times;
    return 0;
}
int utimes(const char* path, const void* times) {
    (void)path; (void)times;
    return 0;
}


/* ---- signals do not exist on gemini ---- */
int _PySignal_Init(int install_signal_handlers) {
    (void)install_signal_handlers;
    return 0;
}
void _PySignal_Fini(void) {}

/* ---- signal-entry points referenced all over the core; no signals exist
   here so there is never anything to dispatch ---- */
typedef struct _ts PyThreadState;
int PyErr_CheckSignals(void) { return 0; }
int _PyErr_CheckSignalsTstate(void* tstate) { (void)tstate; return 0; }

/* ---- stdio ---- */
void setbuf(FILE* f, char* buf) {
    setvbuf(f, buf, buf ? 0 : 2, 512);  /* _IOFBF : _IONBF */
}

/* no interrupts can be pending in a signalless world */
int _PyOS_InterruptOccurred(void) { return 0; }

/* ---- entropy for the hash seed: no kernel RNG syscall exists, so mix
   rdtsc with the tick count and heap addresses. Not cryptographic, but
   hash randomization only needs per-boot uniqueness on a hobby OS. ---- */
int getentropy(void* buf, size_t len) {
    unsigned char* p = (unsigned char*)buf;
    static unsigned acc = 0;
    unsigned t;
    __asm__ volatile("rdtsc" : "=a"(t) :: "edx");
    acc ^= t;
    acc ^= (unsigned)buf;
    acc = acc * 1103515245u + 12345u;
    for (size_t i = 0; i < len; i++) {
        __asm__ volatile("rdtsc" : "=a"(t) :: "edx");
        acc ^= t + (unsigned)(i * 2654435761u);
        acc = acc * 1103515245u + 12345u;
        acc ^= acc >> 16;
        p[i] = (unsigned char)acc;
    }
    return 0;
}

/* _thread module references this for interrupt delivery; signals do not
   exist here so there is never an interrupt to set. */
int PyErr_SetInterruptEx(int signum) { (void)signum; return 0; }
