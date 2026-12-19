#ifndef SYS_RESOURCE_H
#define SYS_RESOURCE_H
/* Stub sys/resource.h for gemini: no kernel rlimits. phpcompat.c
   provides no-op implementations. */
#include <sys/types.h>

struct rlimit {
    unsigned long rlim_cur;
    unsigned long rlim_max;
};
struct rusage {
    long ru_utime;
    long ru_stime;
};

#define RLIMIT_CPU 0
#define RLIMIT_FSIZE 1
#define RLIMIT_DATA 2
#define RLIMIT_STACK 3
#define RLIMIT_CORE 4
#define RLIMIT_NOFILE 5
#define RLIMIT_AS 6
#define RLIM_INFINITY 0x7fffffffUL

#ifdef __cplusplus
extern "C" {
#endif
int getrlimit(int resource, struct rlimit* rlim);
int setrlimit(int resource, const struct rlimit* rlim);
int getrusage(int who, struct rusage* usage);
int getpriority(int which, int who);
int setpriority(int which, int who, int prio);
int nice(int inc);
#ifdef __cplusplus
}
#endif
#endif
