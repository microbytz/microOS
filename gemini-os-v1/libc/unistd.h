#ifndef UNISTD_H
#define UNISTD_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef int pid_t;
typedef int ssize_t;
#include "sys/stat.h"
/* our syscall-backed subset */
int     read(int fd, void* buf, unsigned n);
int     write(int fd, const void* buf, unsigned n);
int     close(int fd);
int     open(const char* path, int flags, ...);
int     lseek(int fd, int off, int whence);
int     rmdir(const char* path);
int     chmod(const char* path, unsigned mode);
int     truncate(const char* path, long len);
int     ftruncate(int fd, long len);
int     isatty(int fd);
pid_t   getpid(void);
void    _exit(int code) __attribute__((noreturn));
void    exit(int code);
int     access(const char* path, int mode);
int     pipe(int fds[2]);
int     dup(int fd);
int     dup2(int oldfd, int newfd);
unsigned sleep(unsigned secs);
unsigned alarm(unsigned secs);
/* stubs we don't have yet — declared for source compat */
pid_t   fork(void);
int     execvp(const char* path, char* const argv[]);
int     execlp(const char* path, const char* arg0, ...);
int     execl(const char* path, const char* arg0, ...);
int     execve(const char* path, char** argv, char** envp);
int     execle(const char* path, const char* arg0, ...);
int     getppid(void);
int     gethostname(char* name, size_t len);
int     getdtablesize(void);
int     waitpid(pid_t pid, int* status, int flags);
int     spawn(const char* path, const char* args);   // non-POSIX: launch by path -> pid
int     spawn2(const char* path, const char* args, int in_fd, int out_fd);
int     spawn3(const char* path, const char* args, int in_fd, int out_fd, int err_fd);
int     getuid(void);
int     geteuid(void);
int     getgid(void);
int     getegid(void);
char*   getlogin(void);
#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif
#define STDIN_FILENO  0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#define F_OK 0
#define R_OK 4
#define W_OK 2
#define X_OK 1
int     getopt(int argc, char* const argv[], const char* optstring);
extern int optind, opterr, optopt;
extern char* optarg;
char*   mktemp(char* tmpl);
int     mkstemp(char* tmpl);
int     umask(int m);
int     link(const char* a, const char* b);
int     symlink(const char* a, const char* b);
ssize_t readlink(const char* path, char* buf, size_t size);
int     flock(int fd, int operation);   // advisory no-op: single-user FS
int     chroot(const char* path);
int     chown(const char* path, int owner, int group);
int     lchown(const char* path, int owner, int group);
long    sysconf(int name);
#define _SC_PAGESIZE 1
#define _SC_PAGE_SIZE 1
#define _SC_OPEN_MAX 2
#define _SC_CLK_TCK 3
#define _SC_ARG_MAX 4
#define _SC_GETGR_R_SIZE_MAX 5
#define _SC_GETPW_R_SIZE_MAX 6
int     appget(int op, const void* s, const void* arg3); // non-POSIX: pkg manager
int     usleep(unsigned usec);
#ifdef __cplusplus
}
#endif
#endif
