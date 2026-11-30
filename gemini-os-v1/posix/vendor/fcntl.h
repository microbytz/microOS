/* compat fcntl.h — maps sbase's <fcntl.h> needs onto gemlibc */
#ifndef _FCNTL_H
#define _FCNTL_H
#include "glibc_min.h"
int open(const char* path, int flags);
#endif
