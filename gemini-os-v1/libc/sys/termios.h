#ifndef GEMLIBC_SYS_TERMIOS_H
#define GEMLIBC_SYS_TERMIOS_H
#include <termios.h>
#ifdef __cplusplus
extern "C" {
#endif
struct winsize { unsigned short ws_row, ws_col, ws_xpixel, ws_ypixel; };
#ifdef __cplusplus
}
#endif
#endif
