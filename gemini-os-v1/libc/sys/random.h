#ifndef GEMLIBC_SYS_RANDOM_H
#define GEMLIBC_SYS_RANDOM_H
#include <stddef.h>
int getentropy(void* buf, size_t len);
#endif
