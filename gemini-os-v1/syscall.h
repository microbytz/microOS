#ifndef SYSCALL_H
#define SYSCALL_H

#include <stdint.h>
#include "isr.h"

// Syscall Numbers
#define SYS_GET_TICKS           0
#define SYS_PMM_ALLOC           1
#define SYS_PMM_FREE            2
#define SYS_GUI_FILL_RECT       3
#define SYS_GUI_DRAW_STRING     4
#define SYS_GUI_SET_PIXEL       5
#define SYS_GUI_WIN_CREATE      6
#define SYS_FS_READ             7
#define SYS_FS_LIST             8
#define SYS_FS_CREATE           9
#define SYS_PROCESS_YIELD       10
#define SYS_PROCESS_SLEEP       11
#define SYS_PROCESS_EXIT        12
#define SYS_PROCESS_CREATE      13
#define SYS_PROCESS_CREATE_USER 14
#define SYS_MEM_ALLOC           15
#define SYS_INPUT_POLL          16
#define SYS_FS_OPEN             17
#define SYS_FS_WRITE            18
#define SYS_FS_SIZE             19
#define SYS_FS_DELETE           20
#define SYS_RTC_TIME            21
#define SYS_SBRK                22
#define SYS_GETPID              23
#define SYS_WRITE               24
#define SYS_READ                25
#define SYS_OPEN                26
#define SYS_CLOSE               27
#define SYS_LSEEK               28
#define SYS_ISATTY              29
#define SYS_FSTAT               30
#define SYS_STAT                31
#define SYS_UNLINK              32
#define SYS_MKDIR               33
#define SYS_GETCWD              34
#define SYS_CHDIR               35
#define SYS_TIMES               36
#define SYS_GETTIMEOFDAY        37
#define SYS_KILL                38
#define SYS_FORK                39   // stub: -ENOSYS
#define SYS_EXECVE              40   // stub: -ENOSYS
#define SYS_WAIT                41   // stub: -ENOSYS
#define SYS_GETDENTS            42
#define SYS_PIPE                43
#define SYS_DUP2                44
#define SYS_FTRUNCATE           45
#define SYS_TRUNCATE            46
#define SYS_SPAWN               47   // spawn(path, args) -> pid; SYS_WAIT(pid) -> exit code
#define SYS_SOCK_SOCKET         48   // socket(af, type) -> fd
#define SYS_SOCK_CONNECT        49   // connect(fd, sockaddr_in*) -> 0 / -EAGAIN / -err
#define SYS_SOCK_SEND           50   // send(fd, buf, len) -> bytes
#define SYS_SOCK_RECV           51   // recv(fd, buf, len) -> bytes / -EAGAIN / 0 EOF
#define SYS_SOCK_DNS            52   // gethostbyname(name*, ip_out*) -> 0 / -EAGAIN / -1
#define SYS_SOCK_BIND           53   // bind(fd, sockaddr_in*) -> 0 / -EADDRINUSE
#define SYS_SOCK_LISTEN         54   // listen(fd, backlog) -> 0
#define SYS_SOCK_ACCEPT         55   // accept(fd) -> new fd / -EAGAIN
#define SYS_SOCK_SENDTO         56   // sendto(fd, buf, len, sockaddr_in*) -> bytes
#define SYS_SOCK_RECVFROM       57   // recvfrom(fd, buf, len, sockaddr_out*) -> bytes
#define SYS_SOCK_GETNAME        58   // getname(fd, is_peer, sockaddr_out*) -> 0
#define SYS_SOCK_SHUTDOWN       59   // shutdown(fd, how) -> 0
#define SYS_SOCK_SELECT         60   // select(nfds, rmask*, wmask*) -> ready count
#define SYS_RENAME              61   // rename(old, new) -> 0 / -errno
#define SYS_SOCK_TLS_CONNECT    62   // tls_wrap(fd, hostname) -> 0/-EAGAIN/-errno
#define SYS_SIGACTION           63   // sigaction(sig, handler, oldout*) -> 0/-EINVAL
#define SYS_SIGRETURN           64   // signal trampoline — restores sigcontext
#define SYS_SIGPROCMASK         65   // sigprocmask(how, set*, oldset*) -> 0
#define SYS_ALARM               66   // alarm(seconds) -> 0
#define SYS_PAUSE               67   // pause() -> -EINTR after handler
#define SYS_THREAD_CREATE       68   // thread_create(entry, arg, ustack_top) -> tid
#define SYS_SPAWN2              69   // spawn2(path, args, in_fd, out_fd) -> pid; fd grafting for pipes/redirects
#define SYS_STDIN_RELEASE       70   // release stdin ownership (shell -> fg child handoff)
#define SYS_MAP_LOW_PAGE        71   // winebox: map a user page below USER_BASE (TEB/PEB)

#define SYS_PROC_LIST           72   // proc_list(buf, max) -> entries written
#define SYS_TCGETATTR           73   // tcgetattr(fd, lflag_out*) -> 0/-err
#define SYS_TCSETATTR           74   // tcsetattr(fd, act, lflag*) -> 0/-err
#define SYS_APPGET              75   // appget(op, s, buf/len) — package installs from user apps
#define SYS_RMDIR               76   // rmdir(path) -> 0/-errno — empty dirs under /APPDATA only
#define SYS_GUI_SET_TITLE       77   // gui_set_title(win_handle, title) -> 0/-1
#define SYS_GUI_WIN_STATE       78   // window state: arg2 op 0=min 1=max
#define SYS_GUI_BLIT            79   // blit(win, x, y, w<<16|h, argb_buf*) bulk pixels
#define SYS_GUI_READ            82   // read(win, x, y, w<<16|h, argb_buf*) bulk pixel readback
                                    // 2=restore 3=geometry(arg3=x|y<<16,
                                    // arg4=w|h<<16) -> 0/-1
#define SYS_KBD_INJECT          83   // kbd_inject(buf, len) — push bytes into the
                                    // keyboard ring as if typed (full routing/echo path)
#define SYS_SPEAKER_BEEP        81   // speaker_beep(freq); freq 0 = stop. Non-blocking.
#define SYS_SPAWN3              80   // spawn3(path,args,in,out,err) — SPAWN2 + stderr
                                    // graft via regs->edi (5th arg). Separate number
                                    // because prebuilt spawn2 binaries leave garbage
                                    // in edi — SPAWN2 must never read it.

// SYS_PROC_LIST row layout � must stay identical in apps/gemini_app.h.
typedef struct {
    uint32_t pid;
    uint8_t  state;      // PROCESS_STATE_*
    uint8_t  is_user;    // 1 = ring-3 app, 0 = kernel thread
    uint8_t  pad[2];
    char     name[32];
} sys_proc_ent_t;

uint32_t syscall_dispatcher(registers_t* regs);

// ---- Shared implementations exposed for the Linux personality (linux.c) ---
struct process;
struct fs_node;
int     fetch_user_path(char* dst, const char* src, uint32_t maxlen);
struct fs_node* resolve_user_path(struct process* cur, const char* path);
struct fs_node* resolve_user_parent(struct process* cur, const char* path,
                                    char* leaf_out, int leaf_max);
int32_t sysimp_read(struct process* cur, uint32_t fd, uint32_t buf, uint32_t len);
int32_t sysimp_write(struct process* cur, uint32_t fd, uint32_t buf, uint32_t len);
int32_t sysimp_lseek(struct process* cur, uint32_t fd, int32_t off, uint32_t whence);
int32_t sysimp_open(struct process* cur, const char* path, uint32_t flags);
int32_t sysimp_sbrk(struct process* cur, int32_t incr);

#endif
