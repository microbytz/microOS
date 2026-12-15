#ifndef FCNTL_H
#define FCNTL_H

#define F_DUPFD  0
#define F_GETFD  1
#define F_SETFD  2
#define F_GETFL  3
#define F_SETFL  4
#define F_SETLK  6
#define F_SETLKW 7

#define F_RDLCK 0
#define F_WRLCK 1
#define F_UNLCK 2

struct flock {
    short l_type;
    short l_whence;
    long  l_start;
    long  l_len;
    int   l_pid;
};
#define F_DUPFD_CLOEXEC 10

#define FD_CLOEXEC 1

#define O_RDONLY 0x00
#define O_WRONLY 0x01
#define O_RDWR   0x02
#define O_CREAT  0x40
#define O_EXCL   0x80
#define O_TRUNC  0x200
#define O_APPEND 0x400
#define O_NONBLOCK 0x800

#ifdef __cplusplus
extern "C" {
#endif
int open(const char* path, int flags, ...);
int fcntl(int fd, int cmd, ...);
int creat(const char* path, int mode);
#ifdef __cplusplus
}
#endif
#endif
