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

// c_iflag bits
#define IGNBRK 0000001
#define BRKINT 0000002
#define IGNPAR 0000004
#define PARMRK 0000010
#define INPCK 0000020
#define ISTRIP 0000040
#define INLCR 0000100
#define IGNCR 0000200
#define ICRNL 0000400
#define IXON  0002000
#define IXOFF 0010000

// c_oflag bits
#define OPOST 0000001
#define ONLCR 0000004

// c_cflag bits
#define CS8   0000060
#define CREAD 0000200
#define HUPCL 0002000

// c_cc indices
#define VINTR 0
#define VQUIT 1
#define VERASE 2
#define VKILL 3
#define VEOF 4
#define VTIME 5
#define VMIN 6
#define VSUSP 10
#define VEOL 11
#define NCCS 19

// winsize ioctls
#define TIOCGWINSZ 0x5413
#define TIOCSWINSZ 0x5414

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


/* round-2 additions: remaining posix bits used by bash/readline */
#define CS5   0000000
#define CS6   0000020
#define CS7   0000040
#define CSIZE 0000060
#define CSTOPB 0000100
#define PARENB 0000400
#define PARODD 0001000
#define ECHOK  0000040
#define ECHOCTL 0001000
#define ECHOKE 0004000
#define IEXTEN 0100000
#define TOSTOP 0000400
#define NOFLSH 0000200
#define PENDIN 0040000
#define TCOOFF 0
#define TCOON  1
#define TCIOFF 2
#define TCION  3
int tcflow(int fd, int action);
int tcgetattr(int fd, struct termios* t);
int tcsetattr(int fd, int act, const struct termios* t);
void cfmakeraw(struct termios* t);
int tcdrain(int fd);
int tcflush(int fd, int sel);
int tcgetpgrp(int fd);
int tcsetpgrp(int fd, int pg);

#endif
