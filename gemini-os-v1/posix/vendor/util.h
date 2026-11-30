/* compat util.h — the sbase helper surface vendored tools use */
#ifndef _SBASE_UTIL_H
#define _SBASE_UTIL_H
#include <stddef.h>

#define BUFSIZ 8192

extern char *argv0;

void eprintf(const char* fmt, ...) __attribute__((noreturn));
void weprintf(const char* fmt, ...);
int  concat(int f1, const char* s1, int f2, const char* s2);
int  writeall(int fd, const void* buf, unsigned len);

#include "arg.h"
#endif
