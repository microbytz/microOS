#ifndef GEMLIBC_UTIME_H
#define GEMLIBC_UTIME_H
struct utimbuf { unsigned actime, modtime; };
int utime(const char* path, const struct utimbuf* times);
int utimes(const char* path, const void* times);
#endif
