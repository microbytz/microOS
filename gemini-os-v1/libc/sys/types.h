#ifndef GEMLIBC_SYS_TYPES_H
#define GEMLIBC_SYS_TYPES_H
#include <stdint.h>
typedef int ssize_t;
typedef int pid_t;
typedef int off_t;
typedef uint32_t ino_t;
typedef int dev_t;
typedef int nlink_t;
typedef int uid_t;
typedef int gid_t;
typedef uint32_t blkcnt_t;
typedef uint32_t blksize_t;
typedef long suseconds_t;
typedef int clockid_t;
#ifndef CLOCK_REALTIME
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#endif
#endif
