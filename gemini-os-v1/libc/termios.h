#ifndef TERMIOS_H
#define TERMIOS_H

typedef unsigned tcflag_t;
typedef unsigned char cc_t;
typedef unsigned speed_t;

struct termios {
    tcflag_t c_iflag;
    tcflag_t c_oflag;
    tcflag_t c_cflag;
    tcflag_t c_lflag;
    cc_t     c_cc[19];
};

// c_lflag bits (standard octal values)
#define ISIG   0000001
#define ICANON 0000002
#define ECHO   0000010
#define ECHOE  0000020
#define ECHONL 0000100

// optional_actions
#define TCSANOW   0
#define TCSADRAIN 1
#define TCSAFLUSH 2

int tcgetattr(int fd, struct termios* t);
int tcsetattr(int fd, int act, const struct termios* t);
void cfmakeraw(struct termios* t);
int tcdrain(int fd);
int tcflush(int fd, int sel);
int tcgetpgrp(int fd);
int tcsetpgrp(int fd, int pg);

#endif
