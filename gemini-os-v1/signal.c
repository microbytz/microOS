// signal.c — POSIX-style signal delivery for ring-3 processes.
//
// Delivery happens on every kernel -> user return path (syscall exit and
// timer-IRQ preemption), so a busy-loop app still takes signals within one
// tick. The interrupted context is pushed as a sigcontext block onto the
// process's own user stack, the frame's eip is pointed at the registered
// handler, and a tiny trampoline (`mov eax, SYS_SIGRETURN; int 0x80`)
// lands back in the kernel when the handler returns.
#include "signal.h"
#include "process.h"
#include "util.h"

extern void serial_write_string(const char* s);
extern void serial_write_hex(uint32_t n);
extern volatile uint32_t timer_ticks;

// Aux info for fault-delivered signals: the ISR fills these before calling
// signal_fault_deliver so the sigcontext can carry them to the handler.
uint32_t signal_fault_addr = 0;    // CR2 for #PF, else faulting eip
uint32_t signal_fault_err  = 0;    // CPU error code / int number

#define SYS_SIGRETURN_NUM 64   // must match syscall.h

// Signals whose default disposition stops the process.
#define SIG_STOP_BITS (SIG_BIT(SIGSTOP) | SIG_BIT(SIGTSTP) | \
                       SIG_BIT(SIGTTIN) | SIG_BIT(SIGTTOU))
// Default disposition: ignore.
#define SIG_IGN_BITS  (SIG_BIT(SIGCHLD) | SIG_BIT(SIGURG) | SIG_BIT(SIGWINCH))
// Everything else terminates (SIGKILL included, always uncatchable).

int sig_send(uint32_t pid, int sig) {
    if (sig <= 0 || sig >= NSIG) return -22;              // -EINVAL
    process_t* p = process_find_by_pid(pid);
    if (!p || p->state == PROCESS_STATE_TERMINATED) return -3; // -ESRCH
    p->sig_pending |= SIG_BIT(sig);
    if (sig == SIGCONT && p->state == PROCESS_STATE_STOPPED)
        p->state = PROCESS_STATE_READY;
    // Wake a sleeping process only if the signal can actually be delivered.
    if (p->state == PROCESS_STATE_BLOCKED &&
        ((SIG_BIT(sig) & SIG_NOMASK_BITS) || !(p->sig_mask & SIG_BIT(sig)))) {
        p->state = PROCESS_STATE_READY;
        p->sleep_ticks = 0;
    }
    return 0;
}

// Write the handler-invocation frame onto the process's user stack and
// rewrite `fr` to enter `handler`. Layout (cdecl call frame):
//   [ret=tramp_va][arg=sig][sigcontext 16*u32][tramp code 8B]
// ctx[13]=fault addr (CR2), ctx[14]=CPU err code, ctx[15]=int number.
// Returns 1 on success, 0 if the user stack can't take the frame.
static int sig_build_frame(registers_t* fr, process_t* p, int sig, uint32_t handler) {
    uint32_t old_mask = p->sig_mask;
    uint32_t ctx[16];
    ctx[0]  = fr->eip;
    ctx[1]  = fr->cs;
    ctx[2]  = fr->eflags;
    ctx[3]  = fr->useresp;
    ctx[4]  = fr->ss;
    ctx[5]  = fr->edi;
    ctx[6]  = fr->esi;
    ctx[7]  = fr->ebp;
    ctx[8]  = fr->ebx;
    ctx[9]  = fr->edx;
    ctx[10] = fr->ecx;
    ctx[11] = fr->eax;
    ctx[12] = old_mask;
    ctx[13] = signal_fault_addr;
    ctx[14] = signal_fault_err;
    ctx[15] = 0;

    const uint32_t ctx_off = 8;                       // after ret+arg
    const uint32_t tramp_off = ctx_off + sizeof(ctx); // 8 + 56 = 64
    const uint32_t frame_sz = tramp_off + 8;          // 72 bytes
    uint32_t new_esp = (fr->useresp - frame_sz - 8) & ~15u;
    if (new_esp >= fr->useresp) return 0;             // wrapped
    if (!user_mem_check((void*)new_esp, frame_sz)) return 0;

    // Trampoline: B8 <imm32> = mov eax,SYS_SIGRETURN ; CD 80 = int 0x80 ; 90 nop
    uint8_t tramp[8] = {0xB8, (uint8_t)SYS_SIGRETURN_NUM, 0, 0, 0, 0xCD, 0x80, 0x90};
    uint32_t tramp_va = new_esp + tramp_off;
    uint32_t head[2] = {tramp_va, (uint32_t)sig};
    if (!copy_to_user((void*)new_esp, head, sizeof(head))) return 0;
    if (!copy_to_user((void*)(new_esp + ctx_off), ctx, sizeof(ctx))) return 0;
    if (!copy_to_user((void*)tramp_va, tramp, sizeof(tramp))) return 0;

    // Enter the handler with the delivered signal (and its own bit) masked.
    p->sig_mask |= SIG_BIT(sig);
    fr->eip = handler;
    fr->useresp = new_esp;
    return 1;
}

uint32_t signal_on_return(registers_t* fr) {
    process_t* p = process_get_current();
    if (!p || !p->is_user || !fr) return (uint32_t)fr;
    if ((fr->cs & 3) != 3) return (uint32_t)fr;         // not a ring-3 frame

    // SIGKILL/SIGSTOP always deliverable; everything else honors the mask.
    uint32_t del = (p->sig_pending & ~p->sig_mask) |
                   (p->sig_pending & SIG_NOMASK_BITS);
    if (!del) return (uint32_t)fr;

    int sig = 0;
    for (int s = 1; s < NSIG; s++)
        if (del & SIG_BIT(s)) { sig = s; break; }
    p->sig_pending &= ~SIG_BIT(sig);

    uint32_t h = p->sig_handlers[sig];
    if (h == SIG_IGN) return (uint32_t)fr;

    if (h == SIG_DFL) {
        if (SIG_BIT(sig) & SIG_IGN_BITS) return (uint32_t)fr;
        if (SIG_BIT(sig) & SIG_STOP_BITS) {
            p->state = PROCESS_STATE_STOPPED;
            serial_write_string("SIG: stop pid=");
            serial_write_hex(p->pid);
            serial_write_string("\r\n");
            return process_switch(fr);
        }
        if (sig == SIGCONT) return (uint32_t)fr;        // continue: no-op here
        // Default terminate (incl. uncatchable SIGKILL).
        serial_write_string("SIG: kill pid=");
        serial_write_hex(p->pid);
        serial_write_string(" sig=");
        serial_write_hex((uint32_t)sig);
        serial_write_string("\r\n");
        p->exit_code = (int32_t)(0x40000000u | (uint32_t)sig);
        process_kill_current();
        return process_switch(fr);
    }

    // Caught: push the handler frame onto the user stack.
    if (!sig_build_frame(fr, p, sig, h)) {
        serial_write_string("SIG: bad frame stack, kill pid=");
        serial_write_hex(p->pid);
        serial_write_string("\r\n");
        process_kill_current();
        return process_switch(fr);
    }
    return (uint32_t)fr;
}

uint32_t signal_fault_deliver(registers_t* fr, int sig) {
    process_t* p = process_get_current();
    if (!p || !p->is_user || !fr) return 0;
    if ((fr->cs & 3) != 3) return 0;
    // A synchronous fault while its signal is blocked cannot be deferred.
    // Kill the process instead of recursively stacking fault handlers.
    if (sig <= 0 || sig >= NSIG || (p->sig_mask & SIG_BIT(sig))) return 0;
    uint32_t h = p->sig_handlers[sig];
    if (h == SIG_DFL || h == SIG_IGN) return 0;         // caller defaults (kill)
    if (!sig_build_frame(fr, p, sig, h)) return 0;
    return (uint32_t)fr;
}

uint32_t signal_sigreturn(registers_t* regs) {
    process_t* p = process_get_current();
    if (!p || !p->is_user) return (uint32_t)regs;
    uint32_t ctx[14];
    // At sigreturn the user stack sits 4 bytes past the frame head — the
    // handler's `ret` already popped the trampoline address. The sigcontext
    // therefore lives at useresp + 4 (head + 8 for ret+arg, minus the 4).
    if (!copy_from_user(ctx, (const void*)(regs->useresp + 4), sizeof(ctx))) {
        process_kill_current();
        return process_switch(regs);
    }
    p->sig_mask = ctx[12] & ~SIG_NOMASK_BITS;
    regs->eip = ctx[0];
    regs->eflags = (ctx[2] & 0x0CD5u) | (regs->eflags & ~0x0CD5u); // arith+DF only
    regs->useresp = ctx[3];
    regs->edi = ctx[5];
    regs->esi = ctx[6];
    regs->ebp = ctx[7];
    regs->ebx = ctx[8];
    regs->edx = ctx[9];
    regs->ecx = ctx[10];
    regs->eax = ctx[11];
    // cs/ss deliberately not restored from the user frame — iret uses the
    // ring-3 selectors the CPU originally pushed.
    return (uint32_t)regs;
}

void sig_tick(void) {
    const process_t* table = process_get_table();
    for (int i = 1; i < MAX_PROCESSES; i++) {
        process_t* p = (process_t*)&table[i];
        if (p->pid == 0 || p->state == PROCESS_STATE_TERMINATED) continue;
        if (p->alarm_deadline && timer_ticks >= p->alarm_deadline) {
            p->alarm_deadline = 0;
            sig_send(p->pid, SIGALRM);
        }
        // SIGKILL must reap even a stopped/blocked process — it never needs
        // a user-mode return to take effect.
        if ((p->sig_pending & SIG_BIT(SIGKILL)) &&
            p->state != PROCESS_STATE_RUNNING) {
            p->exit_code = (int32_t)(0x40000000u | (uint32_t)SIGKILL);
            process_terminate(p->pid);
        }
    }
}
