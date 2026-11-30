// dna_compat.c — Gemini OS platform glue for DotNetAnywhere.
// Sockets are REAL now (mini-libc socket/bind/listen/accept/send/recv ride
// the kernel TCP/UDP via SYS_SOCK_*). Only dynamic loading stays stubbed —
// it fails gracefully.
#include "Compat.h"

void *dlopen(const char *path, int mode) {
	(void)path; (void)mode; return NULL;
}
void *dlsym(void *handle, const char *sym) {
	(void)handle; (void)sym; return NULL;
}
char *dlerror(void) { return (char*)"dynamic loading unsupported"; }

// select() is implemented in mini-libc (kernel SYS_SOCK_SELECT readiness).

// mini-libc has printf/vsnprintf but no vprintf — Crash()/log_f() need it.
#include <stdio.h>
#include <stdarg.h>
int vprintf(const char *fmt, va_list ap) {
	char buf[2048];
	int n = vsnprintf(buf, sizeof(buf), fmt, ap);
	fputs(buf, stdout);
	return n;
}
