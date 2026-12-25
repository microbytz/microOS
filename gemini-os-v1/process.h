#ifndef PROCESS_H
#define PROCESS_H

#include <stdint.h>
#include "isr.h"

struct fs_node;   // forward decl — process.h keeps fd/cwd pointers only

#define MAX_PROCESSES 256
#define PROCESS_NAME_LEN 32
#define KERNEL_STACK_SIZE 16384
#define PROC_MAX_FDS 16
#define PROCESS_CAP_NETWORK 1u
#define PROCESS_CAP_CONTROL 2u

// Per-process open-file entry for the POSIX fd table. fd 0-2 = console.
typedef struct {
    uint8_t  in_use;
    uint8_t  is_console;         // 1 = stdin/stdout/stderr pseudo-fd
    uint8_t  append;             // O_APPEND — writes seek to EOF
    uint8_t  is_pipe;            // 1 = anonymous pipe end
    uint8_t  pipe_write;         // 1 = write end, 0 = read end
    uint8_t  accmode;            // open access mode (0=R,1=W,2=RW) for file fds
    uint8_t  is_socket;          // 1 = network socket
    uint8_t  socket_listener;    // listening socket — node_handle = listener slot + 1
    uint8_t  sock_dgram;         // UDP datagram socket — node_handle = udp slot + 1
    uint8_t  is_tls;             // TLS-wrapped TCP socket — send/recv via BearSSL
    uint8_t  is_epoll;           // epoll instance fd — node_handle = table idx
    uint16_t sock_port;          // bound local port, host byte order (0 = unbound)
    uint32_t node_handle;        // fs_node_handle() cookie, pipe id, or tcp tag
    uint32_t offset;             // file position (or getdents child index)
} proc_fd_t;

// Process states
#define PROCESS_STATE_READY    0
#define PROCESS_STATE_RUNNING  1
#define PROCESS_STATE_BLOCKED  2
#define PROCESS_STATE_TERMINATED 3
#define PROCESS_STATE_STOPPED  4    // SIGSTOP/SIGTSTP — waits for SIGCONT

typedef struct process {
    uint32_t pid;                    // Process ID
    char name[PROCESS_NAME_LEN];      // Process name
    uint32_t state;                  // Current state
    uint32_t esp;                    // Stack pointer (kernel stack when in kernel mode)
    uint32_t ebp;                    // Base pointer
    uint32_t eip;                    // Instruction pointer
    uint8_t* kernel_stack;           // Kernel stack
    uint32_t page_directory;          // Page directory (for future paging)
    uint32_t sleep_ticks;             // Sleep time in ticks
    uint32_t priority;                // Process priority
    struct process* next;             // Next process in queue
    
    // User-mode process fields
    uint8_t is_user;                 // 1 if user-mode process, 0 if kernel-mode
    uint8_t* user_stack;             // User-mode stack
    uint32_t user_esp;               // User stack pointer
    uint32_t user_ss;                // User stack segment selector
    uint32_t user_cs;                // User code segment selector
    uint32_t user_entry;             // User-mode entry point
    uint32_t heap_next_va;           // Next free user-heap VA / program break (0 for kernel)

    // POSIX layer state
    proc_fd_t fd_table[PROC_MAX_FDS]; // fd 0-2 = console; the rest are nodes
    struct fs_node* cwd;              // working directory (NULL = root)
    int32_t  exit_code;               // SYS_PROCESS_EXIT arg, or -1 if killed
    uint32_t parent_pid;              // SYS_SPAWN creator (0 = none)

    // Threading: a thread is a schedulable slot sharing its leader's page
    // directory. shared_pd_owner != 0 marks a thread slot (value = leader
    // pid); the leader owns the directory and its death kills the group.
    uint8_t  is_thread;
    uint32_t shared_pd_owner;         // 0 = owns its own page directory

    // Console window mirroring stdout/stderr (a window_t* — kept opaque here
    // to avoid a gui.h dependency in the process layer).
    void* console_win;

    // Set when the process's console window was destroyed: read(0) returns
    // EOF instead of blocking, so interactive apps exit gracefully while
    // processes that never read stdin keep running headless.
    uint8_t stdin_eof;

    // POSIX signal state. sig_handlers[i] is a user-space VA of the
    // signal(i) handler; 0=SIG_DFL, 1=SIG_IGN. sig_pending/sig_mask are
    // bit sets indexed by signal number. alarm_deadline is in timer_ticks.
    uint32_t sig_pending;
    uint32_t sig_mask;
    uint32_t sig_handlers[32];
    uint32_t alarm_deadline;

    // Terminal line discipline (termios c_lflag bits): ISIG enables
    // Ctrl+C/Z/\ signal delivery, ICANON/ECHO are advisory for apps that
    // set raw mode via tcsetattr.
    uint32_t tty_lflag;

    // FPU/SSE context (FXSAVE area — must be 16-byte aligned). Real i386
    // binaries use x87/SSE freely, so user processes get per-process state.
    uint8_t  fpu_state[512] __attribute__((aligned(16)));

    // Linux i386 compatibility (int 0x80 ABI). is_linux selects the Linux
    // syscall table in syscall_dispatcher. tls_* hold the set_thread_area
    // descriptor (GDT slot 7, selector 0x3B) — musl/uClibc TLS via %gs.
    // linux_mmap_top is the top-down mmap2 allocation cursor.
    uint8_t  is_linux;
    uint8_t  tls_present;
    uint32_t tls_base;
    uint32_t tls_limit;
    uint32_t linux_mmap_top;
    uint32_t linux_umask;
    // mmap2 regions: {base, length, shared_node, file_off} allocated
    // top-down below linux_mmap_top. shared_node is an fs_node_handle when
    // the map is a writable MAP_SHARED file map — munmap writes it back.
    uint32_t linux_mmaps[32][4];

    // Futex + pthread-join support. While BLOCKED on a futex the key is
    // the futex word VA and futex_pd identifies which address space it
    // belongs to (threads of one process share a PD, so the pair is the
    // wait channel). clear_child_tid mirrors CLONE_CHILD_CLEARTID: on
    // thread exit the kernel writes 0 there and wakes one futex waiter —
    // that is how pthread_join rendezvous works in musl.
    uint32_t futex_key;
    uint32_t futex_pd;
    uint32_t clear_child_tid;
    uint32_t capabilities;
    uint8_t app_id[16];
    uint8_t app_id_valid;
    uint32_t debug_owner, debug_line;
    int32_t debug_value;
    uint8_t debug_stopped, debug_step;
    char debug_name[32];
} process_t;

// tty_lflag bits — mirror termios c_lflag (ISIG/ICANON/ECHO).
#define TTY_ISIG          0x01u
#define TTY_ICANON        0x02u
#define TTY_ECHO          0x08u
#define TTY_DEFAULT_LFLAG (TTY_ISIG | TTY_ICANON | TTY_ECHO)

// Process management functions
void process_init(void);
uint32_t process_create(const char* name, void (*entry_point)(void), uint32_t priority);
uint32_t process_create_user(const char* name, void* binary_data, uint32_t binary_size, uint32_t priority);
// Extended form: explicit entry offset into the loaded image and user stack size in pages.
uint32_t process_create_user_ex(const char* name, void* binary_data, uint32_t binary_size,
                                uint32_t entry_offset, uint32_t stack_pages, uint32_t priority);

// Segment description for ELF loading (arbitrary user-space vaddrs).
typedef struct {
    uint32_t vaddr;
    const uint8_t* data;        // kernel pointer to filesz bytes
    uint32_t filesz;            // bytes copied from data
    uint32_t memsz;             // total mapped size (BSS = memsz - filesz)
    uint32_t writable;          // nonzero if the segment permits writes
} user_seg_t;

// Create a ring-3 process from mapped segments (ELF path). Builds a POSIX
// initial stack: argc / argv[] / envp[] / auxv. argv_strings is the app's
// argv (NULL-terminated); env_strings likewise (may be NULL).
uint32_t process_create_user_segments(const char* name, const user_seg_t* segs, uint32_t nsegs,
                                      uint32_t entry_va, uint32_t stack_pages, uint32_t priority,
                                      const char* const* argv_strings,
                                      const char* const* env_strings);

// Linux-compat extras for process_create_user_segments_ex: the ELF program
// header table is copied onto the user stack so the aux vector can point
// AT_PHDR at it (musl/uClibc find PT_TLS this way).
typedef struct {
    const uint8_t* phdrs;       // kernel pointer to phdr table bytes
    uint32_t       phnum;
    uint32_t       phentsize;
} linux_aux_t;

uint32_t process_create_user_segments_ex(const char* name, const user_seg_t* segs, uint32_t nsegs,
                                         uint32_t entry_va, uint32_t stack_pages, uint32_t priority,
                                         const char* const* argv_strings,
                                         const char* const* env_strings,
                                         const linux_aux_t* linux);

// fd helpers for the POSIX syscall layer
int  proc_fd_alloc(process_t* p);                          // free fd slot or -1
void proc_close_all_fds(process_t* p);

// Called when the process's console window is destroyed: marks stdin EOF and
// releases console stdin ownership so the process survives headless.
void process_console_closed(process_t* p);

// Called when an fs node is deleted: clears cwd fields pointing at it.
void process_invalidate_cwd(struct fs_node* node);

// POSIX stdin console ownership (keyboard -> fd 0)
uint32_t process_stdin_owner(void);
void     process_set_stdin_owner(uint32_t pid);
void     process_release_stdin(void);
int      posix_stdin_push(char c);
uint32_t process_stdin_session(void);
void     process_clear_stdin_session(void);
int      posix_stdin_pop(void);
int      posix_stdin_has_data(void);
// Zombie bookkeeping: on termination a record (pid, exit_code) is stored so
// SYS_WAIT can reap children after their slot is freed.
void process_record_exit(uint32_t pid, uint32_t ppid, int32_t code);
// 0 = reaped (*code set), -1 = still running, -2 = no such pid
int  process_wait_status(uint32_t pid, int32_t* code);
// waitpid(-1): any terminated child of ppid -> 0 + pid/code, -1 live child,
// -2 no children at all.
int  process_wait_status_any(uint32_t ppid, int32_t* code, uint32_t* pid_out);
// execve(): rebuild proc's user image in place (pid/fds/cwd survive).
// Returns new initial user esp or 0 (image already torn down -> kill it).
uint32_t process_exec_replace(process_t* proc, const user_seg_t* segs,
                              uint32_t nsegs, uint32_t entry_va,
                              uint32_t stack_pages,
                              const char* const* argv_strings,
                              const char* const* env_strings,
                              const linux_aux_t* linux,
                              const char* new_name);
void process_yield(void);
void process_sleep(uint32_t ticks);
int  process_is_alive(uint32_t pid);
void process_terminate(uint32_t pid);
void process_kill_current(void);
process_t* process_get_current(void);
process_t* process_find_by_pid(uint32_t pid);
// Switches to the next ready process. Returns the stack pointer (interrupt
// frame base) the epilogue should resume on.
uint32_t process_switch(registers_t* regs);
void scheduler_tick(void);

// fork(): clone the caller's user address space + registers. Returns the
// child pid to the parent; the child resumes inside the same syscall with
// eax = 0. Errors: negative errno-style.
uint32_t process_fork(registers_t* regs);
// SYS_THREAD_CREATE: schedulable slot sharing the caller's page directory.
// entry_va/arg/ustack_top are user VAs in the shared space.
uint32_t process_thread_create(uint32_t entry_va, uint32_t arg, uint32_t ustack_top);
// clone(CLONE_VM|CLONE_THREAD): copy the caller's syscall frame into a new
// slot sharing the page directory — the child resumes after its int 0x80
// with eax=0 and esp=child_stack. tls_va is a user_desc* when
// CLONE_SETTLS, ptid/ctid get the child tid per PARENT_SETTID/CHILD_SETTID,
// and CHILD_CLEARTID is honored at exit (futex wake for pthread_join).
uint32_t process_clone_thread(registers_t* regs, uint32_t flags,
                              uint32_t child_stack, uint32_t ptid,
                              uint32_t tls_va, uint32_t ctid);
// futex(): the caller blocks on (pd,uaddr) while *uaddr == val. Returns
// -11 (EAGAIN) if the value already differs; 0 means blocked — the caller
// must switch away. futex_wake wakes up to nwake waiters, returns count.
int futex_wait_current(uint32_t uaddr, uint32_t val);
int futex_wake(process_t* cur, uint32_t uaddr, int nwake);

// Process table access (read-only). Returns pointer to internal fixed table.
const process_t* process_get_table(void);
int process_get_table_count(void);

// System calls
uint32_t syscall_process_yield(registers_t* regs);
uint32_t syscall_process_sleep(registers_t* regs);
uint32_t syscall_process_exit(registers_t* regs);

// Current address space for the active process. Returns the kernel directory
// when no dedicated process directory is active.
uint32_t process_get_page_directory(void);

#endif
