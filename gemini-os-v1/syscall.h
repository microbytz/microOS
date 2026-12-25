#ifndef SYSCALL_H
#define SYSCALL_H

#include <stdint.h>
#include "isr.h"

// Syscall numbers are generated from sdk/abi/gemini-abi.json.
// Semantic notes retained from the original manual table:
#define GEMINI_KERNEL 1
#include "sdk/include/gemini/abi.h"
// SYS_FORK: stub: -ENOSYS
// SYS_EXECVE: stub: -ENOSYS
// SYS_WAIT: stub: -ENOSYS
// SYS_SPAWN: spawn(path, args) -> pid; SYS_WAIT(pid) -> exit code
// SYS_SOCK_SOCKET: socket(af, type) -> fd
// SYS_SOCK_CONNECT: connect(fd, sockaddr_in*) -> 0 / -EAGAIN / -err
// SYS_SOCK_SEND: send(fd, buf, len) -> bytes
// SYS_SOCK_RECV: recv(fd, buf, len) -> bytes / -EAGAIN / 0 EOF
// SYS_SOCK_DNS: gethostbyname(name*, ip_out*) -> 0 / -EAGAIN / -1
// SYS_SOCK_BIND: bind(fd, sockaddr_in*) -> 0 / -EADDRINUSE
// SYS_SOCK_LISTEN: listen(fd, backlog) -> 0
// SYS_SOCK_ACCEPT: accept(fd) -> new fd / -EAGAIN
// SYS_SOCK_SENDTO: sendto(fd, buf, len, sockaddr_in*) -> bytes
// SYS_SOCK_RECVFROM: recvfrom(fd, buf, len, sockaddr_out*) -> bytes
// SYS_SOCK_GETNAME: getname(fd, is_peer, sockaddr_out*) -> 0
// SYS_SOCK_SHUTDOWN: shutdown(fd, how) -> 0
// SYS_SOCK_SELECT: select(nfds, rmask*, wmask*) -> ready count
// SYS_RENAME: rename(old, new) -> 0 / -errno
// SYS_SOCK_TLS_CONNECT: tls_wrap(fd, hostname) -> 0/-EAGAIN/-errno
// SYS_SIGACTION: sigaction(sig, handler, oldout*) -> 0/-EINVAL
// SYS_SIGRETURN: signal trampoline - restores sigcontext
// SYS_SIGPROCMASK: sigprocmask(how, set*, oldset*) -> 0
// SYS_ALARM: alarm(seconds) -> 0
// SYS_PAUSE: pause() -> -EINTR after handler
// SYS_THREAD_CREATE: thread_create(entry, arg, ustack_top) -> tid
// SYS_SPAWN2: spawn2(path, args, in_fd, out_fd) -> pid; fd grafting for pipes/redirects
// SYS_STDIN_RELEASE: release stdin ownership (shell -> fg child handoff)
// SYS_MAP_LOW_PAGE: winebox: map a user page below USER_BASE (TEB/PEB)

// SYS_PROC_LIST: proc_list(buf, max) -> entries written
// SYS_TCGETATTR: tcgetattr(fd, lflag_out*) -> 0/-err
// SYS_TCSETATTR: tcsetattr(fd, act, lflag*) -> 0/-err
// SYS_APPGET: appget(op, s, buf/len) - package installs from user apps
// SYS_RMDIR: rmdir(path) -> 0/-errno - empty dirs under /APPDATA only
// SYS_GUI_SET_TITLE: gui_set_title(win_handle, title) -> 0/-1
// SYS_GUI_WIN_STATE: window state: arg2 op 0=min 1=max
// SYS_GUI_BLIT: blit(win, x, y, w<<16|h, argb_buf*) bulk pixels
// SYS_GUI_READ: read(win, x, y, w<<16|h, argb_buf*) bulk pixel readback
                                    // 2=restore 3=geometry(arg3=x|y<<16,
                                    // arg4=w|h<<16) -> 0/-1
// SYS_KBD_INJECT: kbd_inject(buf, len) - push bytes into the
                                    // keyboard ring as if typed (full routing/echo path)
// SYS_SPEAKER_BEEP: speaker_beep(freq); freq 0 = stop. Non-blocking.
// SYS_SPAWN3: spawn3(path,args,in,out,err) - SPAWN2 + stderr
                                    // graft via regs->edi (5th arg). Separate number
                                    // because prebuilt spawn2 binaries leave garbage
                                    // in edi - SPAWN2 must never read it.

// SYS_PROC_LIST row layout - must stay identical in apps/gemini_app.h.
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
struct fs_node* user_fs_node_from_handle(uint32_t handle);
int user_fs_can_write(struct process* cur, struct fs_node* node);
int user_fs_protected_root(struct fs_node* node);
int user_fs_access(struct process* cur, struct fs_node* node);
struct fs_node* resolve_user_parent(struct process* cur, const char* path,
                                    char* leaf_out, int leaf_max);
int32_t sysimp_read(struct process* cur, uint32_t fd, uint32_t buf, uint32_t len);
int32_t sysimp_write(struct process* cur, uint32_t fd, uint32_t buf, uint32_t len);
int32_t sysimp_lseek(struct process* cur, uint32_t fd, int32_t off, uint32_t whence);
int32_t sysimp_open(struct process* cur, const char* path, uint32_t flags);
int32_t sysimp_sbrk(struct process* cur, int32_t incr);

#endif
