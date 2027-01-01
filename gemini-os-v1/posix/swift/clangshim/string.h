/* Minimal string.h shim for the freestanding Embedded Swift clang target.
 * Implementations live in posix/swift/runtime.c. */
#ifndef GEMINI_SWIFT_CLANGSHIM_STRING_H
#define GEMINI_SWIFT_CLANGSHIM_STRING_H
#include <stddef.h>
void *memset(void *dst, int value, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
#endif
