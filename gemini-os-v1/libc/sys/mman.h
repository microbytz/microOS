#ifndef SYS_MMAN_H
#define SYS_MMAN_H
/* Stub sys/mman.h for gemini: no kernel mmap. phpcompat.c provides
   malloc-backed implementations of these functions. */
#include <stddef.h>
#include <sys/types.h>

#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define PROT_NONE 0

#define MAP_SHARED 1
#define MAP_PRIVATE 2
#define MAP_FIXED 0x10
#define MAP_ANONYMOUS 0x20
#define MAP_ANON MAP_ANONYMOUS
#define MAP_FAILED ((void*)-1)

#define MS_ASYNC 1
#define MS_SYNC 2
#define MS_INVALIDATE 4

#define MADV_NORMAL 0
#define MADV_RANDOM 1
#define MADV_SEQUENTIAL 2
#define MADV_WILLNEED 3
#define MADV_DONTNEED 4
#define MADV_NOHUGEPAGE 5

#define MREMAP_MAYMOVE 1
#define MREMAP_FIXED 2

#ifdef __cplusplus
extern "C" {
#endif
void* mmap(void* addr, size_t len, int prot, int flags, int fd, off_t offset);
int   munmap(void* addr, size_t len);
int   mprotect(void* addr, size_t len, int prot);
void* mremap(void* old_address, size_t old_size, size_t new_size,
             int flags, ...);
int   madvise(void* addr, size_t len, int advice);
int   getpagesize(void);
#ifdef __cplusplus
}
#endif
#endif
