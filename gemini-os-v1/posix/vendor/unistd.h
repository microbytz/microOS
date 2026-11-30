/* compat unistd.h — maps sbase's <unistd.h> needs onto gemlibc */
#ifndef _UNISTD_H
#define _UNISTD_H
typedef int ssize_t;
int open(const char* path, int flags);
int read(int fd, void* buf, unsigned len);
int write(int fd, const void* buf, unsigned len);
int close(int fd);
int lseek(int fd, int off, int whence);
int isatty(int fd);
unsigned sleep(unsigned sec);
#endif
