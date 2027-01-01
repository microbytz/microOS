/* Minimal stdlib.h shim for the freestanding Embedded Swift clang target.
 * Implementations live in posix/swift/runtime.c. */
#ifndef GEMINI_SWIFT_CLANGSHIM_STDLIB_H
#define GEMINI_SWIFT_CLANGSHIM_STDLIB_H
#include <stddef.h>
void *malloc(size_t size);
void free(void *ptr);
void *calloc(size_t n, size_t size);
#endif
