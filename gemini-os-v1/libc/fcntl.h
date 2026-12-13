#ifndef FCNTL_H
#define FCNTL_H
#define FD_CLOEXEC 1
#ifdef __cplusplus
extern "C" {
#define F_GETFD 3
#define F_SETFD 4
#define F_GETFL 5
#define F_SETFL 6
int fcntl(int fd, int cmd, ...);
#endif
#define O_RDONLY 0x00
#define O_WRONLY 0x01
#define O_RDWR   0x02
#define O_CREAT  0x40
#define O_EXCL   0x80
#define O_TRUNC  0x200
#define O_APPEND 0x400
#define O_NONBLOCK 0x800
int open(const char* path, int flags, ...);
int fcntl(int fd, int cmd, ...);
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define F_SETLK 6
#define F_SETLKW 7
#define F_WRLCK 1
#define F_UNLCK 2
#define F_RDLCK 0
struct flock {
    short l_type;
    short l_whence;
    long l_start;
    long l_len;
    int l_pid;
};
int fsync(int fd);
#ifdef __cplusplus
}
#endif
#endif
