#ifndef GEMLIBC_SYS_TIMEB_H
#define GEMLIBC_SYS_TIMEB_H
#include <time.h>
struct timeb { time_t time; unsigned short millitm; short timezone; short dstflag; };
#ifdef __cplusplus
extern "C"
#endif
int ftime(struct timeb* tp);
#endif
