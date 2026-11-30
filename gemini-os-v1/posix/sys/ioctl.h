#ifndef GEMLIBC_SYS_IOCTL_H
#define GEMLIBC_SYS_IOCTL_H
#ifdef __cplusplus
extern "C" {
#endif
int ioctl(int fd, unsigned long req, ...);
#define TIOCGWINSZ 0x5413
#ifdef __cplusplus
}
#endif
#endif
