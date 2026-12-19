#ifndef TIME_H
#define TIME_H
#include <stddef.h>

#ifndef _TIME_T_DEFINED
#define _TIME_T_DEFINED
typedef unsigned int time_t;
#endif
#ifndef _CLOCK_T_DEFINED
#define _CLOCK_T_DEFINED
typedef unsigned int clock_t;
#endif

struct tm {
    int tm_sec, tm_min, tm_hour;
    int tm_mday, tm_mon, tm_year;
    int tm_wday, tm_yday, tm_isdst;
    long tm_gmtoff;
    char* tm_zone;
};
#ifdef __cplusplus
extern "C" {
#endif

struct timeval { time_t tv_sec; long tv_usec; };
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define CLOCK_PROCESS_CPUTIME_ID 2
#define CLOCK_THREAD_CPUTIME_ID 3
struct timespec { time_t tv_sec; long tv_nsec; };
int clock_gettime(int clk, struct timespec* ts);
int clock_getres(int clk, struct timespec* res);
int nanosleep(const struct timespec* req, struct timespec* rem);
struct tms { unsigned tms_utime, tms_stime, tms_cutime, tms_cstime; };

#define CLOCKS_PER_SEC 50   /* kernel timer runs at 50 Hz */

time_t   time(time_t* t);
int      gettimeofday(struct timeval* tv, void* tz);
clock_t  times(struct tms* t);
clock_t  clock(void);
struct tm* gmtime(const time_t* t);
struct tm* localtime(const time_t* t);
struct tm* localtime_r(const time_t* t, struct tm* r);
struct tm* gmtime_r(const time_t* t, struct tm* r);
double   difftime(time_t t1, time_t t0);
time_t   mktime(struct tm* t);
size_t   strftime(char* s, size_t max, const char* fmt, const struct tm* t);
char*    ctime(const time_t* t);
char*    asctime(const struct tm* t);
void     tzset(void);
#ifdef __cplusplus
}
#endif
#endif
