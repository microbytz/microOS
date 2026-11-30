// compat.c — sbase helper implementations on top of gemlibc.
// Vendored upstream sources stay unmodified; this file bridges them.
#include "stdio.h"
#include "stdlib.h"
#include "glibc_min.h"

extern int errno;

char* argv0;

static void ewrite(const char* s) {
    unsigned n = 0;
    while (s[n]) n++;
    write(2, s, n);
}

static const char* errstr(int e) {
    switch (e) {
    case 2:  return "no such file or directory";
    case 3:  return "no such process";
    case 9:  return "bad file descriptor";
    case 11: return "try again";
    case 17: return "file exists";
    case 24: return "too many open files";
    case 34: return "result too large";
    case 38: return "function not implemented";
    default: return "error";
    }
}

void weprintf(const char* fmt, ...) {
    char buf[256];
    void* ap = (void*)(&fmt + 1);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    if (n > 0) write(2, buf, (unsigned)n);
    ewrite(" ");
    ewrite(errstr(errno));
    ewrite("\n");
}

void eprintf(const char* fmt, ...) {
    char buf[256];
    void* ap = (void*)(&fmt + 1);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    if (n > 0) write(2, buf, (unsigned)n);
    exit(1);
}

int writeall(int fd, const void* buf, unsigned len) {
    const char* p = (const char*)buf;
    unsigned done = 0;
    while (done < len) {
        int w = write(fd, p + done, len - done);
        if (w <= 0) return -1;
        done += (unsigned)w;
    }
    return 0;
}
