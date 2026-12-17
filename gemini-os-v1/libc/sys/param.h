#ifndef GEMLIBC_SYS_PARAM_H
#define GEMLIBC_SYS_PARAM_H
// Minimal sys/param.h — just the MIN/MAX macros and path limit consumers need.
#ifndef MIN
#define MIN(a,b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a,b) ((a) > (b) ? (a) : (b))
#endif
#define MAXPATHLEN 1024
#endif
