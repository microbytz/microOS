#ifndef SYS_WAIT_H
#define SYS_WAIT_H
#ifdef __cplusplus
extern "C" {
#endif
#define WNOHANG 1
#define WIFEXITED(s)   (((s) & 0x7f) == 0)
#define WEXITSTATUS(s) (((s) >> 8) & 0xff)
#define WIFSIGNALED(s) (((s) & 0x7f) != 0 && ((s) & 0x7f) != 0x7f)
#define WTERMSIG(s)    ((s) & 0x7f)
int waitpid(int pid, int* status, int flags);
int wait(int* status);
#ifdef __cplusplus
}
#endif
#endif
