#ifndef GEMLIBC_SYS_TERMIOS_H
#define GEMLIBC_SYS_TERMIOS_H
#ifdef __cplusplus
extern "C" {
#endif
struct termios { unsigned c_iflag, c_oflag, c_cflag, c_lflag; unsigned char c_cc[32]; };
struct winsize { unsigned short ws_row, ws_col, ws_xpixel, ws_ypixel; };
int tcgetattr(int fd, struct termios* t);
int tcsetattr(int fd, int act, const struct termios* t);
#ifdef __cplusplus
}
#endif
#endif
