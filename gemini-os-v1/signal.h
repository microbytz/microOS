#ifndef SIGNAL_H
#define SIGNAL_H

#include <stdint.h>
#include "isr.h"

// Linux-compatible signal numbers (subset).
#define SIGHUP    1
#define SIGINT    2
#define SIGQUIT   3
#define SIGILL    4
#define SIGTRAP   5
#define SIGABRT   6
#define SIGBUS    7
#define SIGFPE    8
#define SIGKILL   9
#define SIGUSR1   10
#define SIGSEGV   11
#define SIGUSR2   12
#define SIGPIPE   13
#define SIGALRM   14
#define SIGTERM   15
#define SIGSTKFLT 16
#define SIGCHLD   17
#define SIGCONT   18
#define SIGSTOP   19
#define SIGTSTP   20
#define SIGTTIN   21
#define SIGTTOU   22
#define SIGURG    23
#define SIGXCPU   24
#define SIGXFSZ   25
#define SIGVTALRM 26
#define SIGPROF   27
#define SIGWINCH  28
#define SIGIO     29
#define SIGPWR    30
#define SIGSYS    31
#define NSIG      32

// Handler values stored in proc->sig_handlers (user-space function pointer
// otherwise).
#define SIG_DFL 0u
#define SIG_IGN 1u

// sigprocmask 'how' values (POSIX).
#define SIG_BLOCK   0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2

#define SIG_BIT(s) (1u << (s))

// Signals that can neither be caught nor blocked.
#define SIG_NOMASK_BITS (SIG_BIT(SIGKILL) | SIG_BIT(SIGSTOP))

// Mark a signal pending on a process and wake it if the signal is
// deliverable. Returns 0 or -ESRCH (3) / -EINVAL (22).
int sig_send(uint32_t pid, int sig);

// Called on every kernel -> ring-3 return path with the frame about to be
// resumed. Delivers at most one pending signal: rewrites the frame to enter
// the handler, applies the default action, or returns the frame unchanged.
// The returned pointer is what the interrupt epilogue must resume on.
uint32_t signal_on_return(registers_t* frame);

// Synchronous fault path: used by isr_handler for ring-3 CPU exceptions.
// If the process caught the signal the frame is rewritten to enter the
// handler and the function returns (frame pointer). Otherwise the caller
// proceeds with the default action (kill).
uint32_t signal_fault_deliver(registers_t* frame, int sig);

// SYS_SIGRETURN implementation: restore the interrupted context saved in
// the user-stack signal frame. Returns the frame to resume on.
uint32_t signal_sigreturn(registers_t* regs);

// Timer tick: fire pending SIGALRM deadlines.
void sig_tick(void);

#endif
