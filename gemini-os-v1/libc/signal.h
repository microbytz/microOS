#ifndef SIGNAL_H
#define SIGNAL_H
#ifdef __cplusplus
extern "C" {
#endif
#define SIGABRT 6
#define SIGFPE  8
#define SIGILL  4
#define SIGINT  2
#define SIGSEGV 11
#define SIGTERM 15
#define SIGPIPE 13
#define SIGHUP  1
#define SIGQUIT 3
#define SIGKILL 9
#define SIGALRM 14
#define SIGUSR1 10
#define SIGUSR2 12
#define SIGCHLD 17
#define SIGCONT 18
#define SIGSTOP 19
#define SIGTSTP 20
#define SIG_ERR ((void(*)(int))-1)
#define SIG_DFL ((void(*)(int))0)
#define SIG_IGN ((void(*)(int))1)
typedef int sig_atomic_t;
void (*signal(int sig, void (*handler)(int)))(int);
int raise(int sig);
int kill(int pid, int sig);
#ifdef __cplusplus
}
#endif
#endif
