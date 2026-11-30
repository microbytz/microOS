#ifndef SYS_SELECT_H
#define SYS_SELECT_H
#ifdef __cplusplus
extern "C" {
#endif
#define FD_SETSIZE 32
typedef struct { unsigned bits[1]; } fd_set;
#define FD_ZERO(s)   ((s)->bits[0] = 0)
#define FD_SET(fd,s) ((s)->bits[0] |= (1u << (fd)))
#define FD_CLR(fd,s) ((s)->bits[0] &= ~(1u << (fd)))
#define FD_ISSET(fd,s) ((s)->bits[0] & (1u << (fd)))
int select(int nfds, fd_set* r, fd_set* w, fd_set* e, void* tv);
#ifdef __cplusplus
}
#endif
#endif
