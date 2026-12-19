#ifndef GEMLIBC_SYS_TIME_H
#define GEMLIBC_SYS_TIME_H
// timeval/timespec/gettimeofday already live in <time.h> in gemlibc.
#include <time.h>
#include <sys/select.h>

struct timezone { int tz_minuteswest; int tz_dsttime; };

#define timercmp(a, b, op) \
    (((a)->tv_sec == (b)->tv_sec) ? \
     ((a)->tv_usec op (b)->tv_usec) : \
     ((a)->tv_sec op (b)->tv_sec))
#define timersub(a, b, result) do { \
    (result)->tv_sec = (a)->tv_sec - (b)->tv_sec; \
    (result)->tv_usec = (a)->tv_usec - (b)->tv_usec; \
    if ((result)->tv_usec < 0) { \
        --(result)->tv_sec; \
        (result)->tv_usec += 1000000; \
    } \
} while (0)
#endif
