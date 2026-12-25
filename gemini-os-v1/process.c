#include "process.h"
#include "pmm.h"
#include "paging.h"
#include "util.h"
#include "idt.h"
#include "pic.h"
#include "gdt.h"
#include "tss.h"
#include "syscall.h"
#include "signal.h"

// Return-address target for kernel processes whose entry point returns:
// goes through the real exit path so the process is unlinked and the
// scheduler switches away.
static void process_exit_trampoline(void) {
    __asm__ volatile("mov %0, %%eax; int $0x80" :: "i"(SYS_PROCESS_EXIT) : "eax");
    for (;;) __asm__ volatile("hlt");
}

static process_t processes[MAX_PROCESSES];
static process_t* current_process = 0;
static process_t* ready_queue = 0;
static uint32_t next_pid = 1;
static uint32_t current_pid = 0;

// POSIX stdin: a process that calls read(0) claims the console; the kernel's
// key router then feeds this ring instead of delivering to windows. Only one
// owner at a time — cleared when the owner exits.
#define STDIN_RING_SIZE 256
static char stdin_ring[STDIN_RING_SIZE];
static uint32_t stdin_head, stdin_tail;
static uint32_t stdin_owner_pid = 0;
// Sticky console session: a shell that hands stdin off for a foreground
// child remains the typeahead target — keys typed while the command runs
// still queue in the ring instead of falling through to desktop windows.
static uint32_t stdin_session_pid = 0;

uint32_t process_stdin_owner(void) { return stdin_owner_pid; }
uint32_t process_stdin_session(void) { return stdin_session_pid; }
void process_clear_stdin_session(void) {
    stdin_session_pid = 0;
    stdin_head = stdin_tail = 0;
}

void process_set_stdin_owner(uint32_t pid) {
    // Never steal stdin from a live owner — ownership transfers only when the
    // console is unowned or the previous owner has exited.
    if (stdin_owner_pid && stdin_owner_pid != pid &&
        process_is_alive(stdin_owner_pid)) return;
    if (stdin_owner_pid != pid) {
        // Flush the ring when ownership changes hands between processes —
        // EXCEPT when claiming from the unowned state: bytes queued while
        // unowned are typeahead from a shell's foreground handoff window
        // and belong to whatever reads next (posix tty queue semantics).
        if (stdin_owner_pid != 0)
            stdin_head = stdin_tail = 0;
        stdin_owner_pid = pid;
    }
}

// The current owner hands stdin off (a shell yielding to a foreground
// child). The next reader claims it as usual; the owner is remembered as
// the sticky session so typeahead during the command is not lost.
void process_release_stdin(void) {
    if (current_process && stdin_owner_pid == current_process->pid) {
        stdin_session_pid = stdin_owner_pid;
        stdin_owner_pid = 0;
    }
}

// Push a typed char into the console-owner's stdin ring (called by the
// kernel key router). Returns 0 on success, -1 when full (char dropped).
int posix_stdin_push(char c) {
    uint32_t next = (stdin_head + 1) % STDIN_RING_SIZE;
    if (next == stdin_tail) return -1;
    stdin_ring[stdin_head] = c;
    stdin_head = next;
    return 0;
}

// Pop one char; 0 when empty.
int posix_stdin_pop(void) {
    if (stdin_head == stdin_tail) return 0;
    char c = stdin_ring[stdin_tail];
    stdin_tail = (stdin_tail + 1) % STDIN_RING_SIZE;
    return c;
}

int posix_stdin_has_data(void) { return stdin_head != stdin_tail; }

void process_console_closed(process_t* p) {
    if (!p) return;
    p->stdin_eof = 1;
    if (stdin_owner_pid == p->pid) {
        stdin_owner_pid = 0;
        stdin_head = stdin_tail = 0;
    }
    if (stdin_session_pid == p->pid) {
        stdin_session_pid = 0;
        stdin_head = stdin_tail = 0;
    }
}

// IRQ-safe critical sections: the timer IRQ walks ready_queue concurrently,
// so queue mutations must be atomic w.r.t. interrupts. Save/restore IF so we
// don't wrongly re-enable interrupts inside an IRQ or cli'd context.
static inline uint32_t irq_save(void) {
    uint32_t f;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(f) :: "memory");
    return f;
}
static inline void irq_restore(uint32_t f) {
    __asm__ volatile("pushl %0; popfl" :: "r"(f) : "memory");
}

static void process_unlink_from_queue(process_t* proc) {
    uint32_t f = irq_save();
    if (!proc || !ready_queue) {
        irq_restore(f);
        return;
    }

    if (ready_queue == proc) {
        ready_queue = proc->next;
        irq_restore(f);
        return;
    }

    process_t* prev = ready_queue;
    while (prev && prev->next != proc) {
        prev = prev->next;
    }

    if (prev) {
        prev->next = proc->next;
    }
    irq_restore(f);
}

static void process_enqueue(process_t* proc) {
    uint32_t f = irq_save();
    proc->next = ready_queue;
    ready_queue = proc;
    irq_restore(f);
}

static void process_release_resources(process_t* proc) {
    if (!proc) {
        return;
    }

    // Close any windows the process owned before its memory goes away.
    if (proc->pid && proc->is_user) {
        // Never leak a playing tone past process death.
        extern void speaker_stop(void);
        speaker_stop();
    }

    if (proc->pid) {
        extern void gui_close_process_windows(uint32_t pid);
        extern void gui_process_exited(void* win);
        gui_close_process_windows(proc->pid);
        // If the process's console window is still open and holding keyboard
        // focus, return focus to the window beneath it (the terminal) so the
        // user can keep typing without clicking.
        if (proc->console_win) {
            gui_process_exited(proc->console_win);
        }
        proc_close_all_fds(proc);
        proc->cwd = 0;
        proc->stdin_eof = 0;
        if (stdin_owner_pid == proc->pid) {
            stdin_owner_pid = 0;
            stdin_head = stdin_tail = 0;
        }
    }

    if (proc->kernel_stack) {
        pmm_free_pages(proc->kernel_stack, 4);
        proc->kernel_stack = 0;
    }

    // user_stack pages are freed by paging_destroy_address_space below
    proc->user_stack = 0;

    // A thread's page directory belongs to its group leader — freeing it
    // here would unmap the still-running siblings.
    if (proc->page_directory && !proc->shared_pd_owner &&
        proc->page_directory != (uint32_t)paging_get_kernel_directory()) {
        paging_destroy_address_space((uint32_t*)proc->page_directory);
    }

    proc->page_directory = 0;
    proc->shared_pd_owner = 0;
    proc->is_thread = 0;
    proc->pid = 0;
    proc->state = PROCESS_STATE_TERMINATED;
    proc->esp = 0;
    proc->ebp = 0;
    proc->eip = 0;
    proc->sleep_ticks = 0;
    proc->priority = 0;
    proc->next = 0;
    proc->is_user = 0;
    proc->user_stack = 0;
    proc->user_esp = 0;
    proc->user_ss = 0;
    proc->user_cs = 0;
    proc->user_entry = 0;
    proc->exit_code = -1;
    proc->parent_pid = 0;
    proc->sig_pending = 0;
    proc->sig_mask = 0;
    proc->alarm_deadline = 0;
    proc->tty_lflag = TTY_DEFAULT_LFLAG;
    memset(proc->sig_handlers, 0, sizeof(proc->sig_handlers));
}

const process_t* process_get_table(void) {
    return processes;
}

process_t* process_find_by_pid(uint32_t pid) {
    if (pid == 0) return 0;   // the idle task is not a findable/killable process
    for (int i = 1; i < MAX_PROCESSES; i++) {
        if (processes[i].pid == pid) return &processes[i];
    }
    return 0;
}

// A deleted node may be a process's cwd — clear any stale cwd pointers so
// relative path resolution can't silently rebind to a reused node slot.
void process_invalidate_cwd(struct fs_node* node) {
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (processes[i].cwd == node) processes[i].cwd = 0;
    }
}

int process_get_table_count(void) {
    return MAX_PROCESSES;
}

// Initialize process management
void process_init(void) {
    // Clear all process structures
    for (int i = 0; i < MAX_PROCESSES; i++) {
        processes[i].pid = 0;
        processes[i].state = PROCESS_STATE_TERMINATED;
        processes[i].kernel_stack = 0;
        processes[i].next = 0;
    }
    
    // Create kernel idle process (PID 0)
    current_process = &processes[0];
    current_process->pid = 0;
    current_process->state = PROCESS_STATE_RUNNING;
    current_process->priority = 0;
    current_process->eip = 0;
    current_process->esp = 0;
    current_process->ebp = 0;
    current_process->kernel_stack = (uint8_t*)pmm_alloc_pages(4);
    if (!current_process->kernel_stack) {
        kernel_panic("process: unable to allocate idle kernel stack");
    }
    current_process->page_directory = (uint32_t)paging_get_kernel_directory();
    util_strlcpy(current_process->name, "IDLE", PROCESS_NAME_LEN);
    current_pid = 0;
    
    ready_queue = current_process;
}

// Create a new process
uint32_t process_create(const char* name, void (*entry_point)(void), uint32_t priority) {
    // Find free process slot
    process_t* proc = 0;
    for (int i = 1; i < MAX_PROCESSES; i++) {
        if (processes[i].state == PROCESS_STATE_TERMINATED) {
            proc = &processes[i];
            break;
        }
    }
    
    if (!proc) return 0; // No free slots
    
    // Initialize process
    proc->pid = next_pid++;
    proc->state = PROCESS_STATE_READY;
    proc->priority = priority;
    proc->sleep_ticks = 0;
    proc->page_directory = (uint32_t)paging_create_address_space();
    if (!proc->page_directory) {
        proc->pid = 0;
        proc->state = PROCESS_STATE_TERMINATED;
        return 0;
    }
    
    // Copy name
    if (name) {
        util_strlcpy(proc->name, name, PROCESS_NAME_LEN);
    } else {
        util_strlcpy(proc->name, "UNKNOWN", PROCESS_NAME_LEN);
    }
    
    // Allocate kernel stack
    proc->kernel_stack = (uint8_t*)pmm_alloc_pages(4);
    if (!proc->kernel_stack) {
        paging_destroy_address_space((uint32_t*)proc->page_directory);
        proc->page_directory = 0;
        proc->pid = 0;
        proc->state = PROCESS_STATE_TERMINATED;
        return 0;
    }
    
    // Set up the initial kernel-stack frame matching the interrupt epilogue:
    // popa (8 regs) -> add esp,8 (int/err) -> iret (eip/cs/eflags). A return
    // address sits above eflags so a bare `ret` from entry_point exits cleanly.
    uint32_t* stack_top = (uint32_t*)(proc->kernel_stack + KERNEL_STACK_SIZE);

    *(--stack_top) = (uint32_t)process_exit_trampoline; // return address
    *(--stack_top) = 0x202;             // EFLAGS
    *(--stack_top) = CODE_SEG;          // CS
    *(--stack_top) = (uint32_t)entry_point; // EIP
    *(--stack_top) = 0;                 // err_code
    *(--stack_top) = 0;                 // int_no
    *(--stack_top) = 0;                 // EAX
    *(--stack_top) = 0;                 // ECX
    *(--stack_top) = 0;                 // EDX
    *(--stack_top) = 0;                 // EBX
    *(--stack_top) = 0;                 // ESP (popa skips this slot)
    stack_top -= 1;
    *stack_top = (uint32_t)stack_top;   // EBP (defined behavior: no unsequenced mod+read)
    *(--stack_top) = 0;                 // ESI
    *(--stack_top) = 0;                 // EDI

    proc->esp = (uint32_t)stack_top;
    proc->ebp = (uint32_t)stack_top;
    proc->eip = (uint32_t)entry_point;

    // Add to ready queue
    process_enqueue(proc);
    
    return proc->pid;
}

// User-space addresses live above the 128MB identity-mapped kernel range:
// the kernel maps all PMM-managed RAM in PDEs 0-31 (shared into every
// process, supervisor-only), so user-accessible pages need private PDEs
// marked PAGE_USER in the 32+ range.
#define USER_BASE_ADDR 0x08000000
#define USER_STACK_ADDR 0x08800000
#define USER_STACK_SIZE 4096

// Create a new user-mode process (flat binary, entry at image base, 4KB stack)
uint32_t process_create_user(const char* name, void* binary_data, uint32_t binary_size, uint32_t priority) {
    return process_create_user_ex(name, binary_data, binary_size, 0, 1, priority);
}

// Create a new user-mode process with explicit entry offset and stack size
uint32_t process_create_user_ex(const char* name, void* binary_data, uint32_t binary_size,
                                uint32_t entry_offset, uint32_t stack_pages, uint32_t priority) {
    user_seg_t seg = { USER_BASE_ADDR, (const uint8_t*)binary_data, binary_size, binary_size, 1 };
    return process_create_user_segments(name, &seg, 1, USER_BASE_ADDR + entry_offset,
                                        stack_pages, priority, 0, 0);
}

// General ring-3 process constructor: maps caller-supplied segments at their
// declared virtual addresses, builds a POSIX-style initial stack
// (argc/argv/envp/auxv), installs the exit thunk, and enqueues.
// Runs with the new page directory loaded while populating user memory.
uint32_t process_create_user_segments(const char* name, const user_seg_t* segs, uint32_t nsegs,
                                      uint32_t entry_va, uint32_t stack_pages, uint32_t priority,
                                      const char* const* argv_strings,
                                      const char* const* env_strings) {
    return process_create_user_segments_ex(name, segs, nsegs, entry_va, stack_pages, priority,
                                           argv_strings, env_strings, 0);
}

// Map PT_LOAD segments into proc's page directory (the PD must be the
// CURRENT address space — filesz bytes are memcpy'd through user VAs).
// Returns 0 on success, -1 on frame exhaustion.
static int user_image_map(process_t* proc, const user_seg_t* segs, uint32_t nsegs) {
    for (uint32_t s = 0; s < nsegs; s++) {
        const user_seg_t* seg = &segs[s];
        if (seg->memsz == 0) continue;
        uint32_t lo = seg->vaddr & ~(PAGE_SIZE - 1);
        uint32_t hi = (seg->vaddr + seg->memsz + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
        for (uint32_t va = lo; va < hi; va += PAGE_SIZE) {
            // Two PT_LOADs can share a boundary page when their vaddrs are
            // not page-aligned — reuse the existing mapping instead of
            // orphaning the frame and wiping the earlier segment's bytes.
            uint32_t pde = ((uint32_t*)proc->page_directory)[va >> 22];
            if (pde & PAGE_PRESENT) {
                uint32_t* pt = (uint32_t*)(pde & 0xFFFFF000);
                if (pt[(va >> 12) & 0x3FF] & PAGE_PRESENT) continue;
            }
            uint32_t phys = (uint32_t)pmm_alloc_page();
            if (!phys) return -1;
            if (map_page_for_directory((uint32_t*)proc->page_directory, va, phys,
                                       PAGE_RW | PAGE_USER) < 0) {
                pmm_free_page((void*)phys);
                return -1;
            }
            memset((void*)va, 0, PAGE_SIZE);
        }
        // Copy file bytes into the mapped region (kernel VA == user VA here
        // because the region is also mapped writable in this PD).
        if (seg->filesz && seg->data)
            memcpy((void*)seg->vaddr, seg->data, seg->filesz);
    }
    // Apply permissions after copying. Shared boundary pages must be writable
    // when any segment occupying the page requests write access.
    uint32_t* directory = (uint32_t*)proc->page_directory;
    for (uint32_t s = 0; s < nsegs; s++) {
        const user_seg_t* seg = &segs[s];
        if (!seg->memsz || seg->writable) continue;
        uint32_t lo = seg->vaddr & ~(PAGE_SIZE - 1);
        uint32_t hi = (seg->vaddr + seg->memsz + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
        for (uint32_t va = lo; va < hi; va += PAGE_SIZE) {
            int writable = 0;
            for (uint32_t t = 0; t < nsegs; t++) {
                const user_seg_t* other = &segs[t];
                if (other->writable && other->memsz &&
                    other->vaddr < va + PAGE_SIZE && other->vaddr + other->memsz > va) {
                    writable = 1;
                    break;
                }
            }
            if (!writable) {
                uint32_t* pt = (uint32_t*)(directory[va >> 22] & 0xFFFFF000);
                pt[(va >> 12) & 0x3FF] &= ~PAGE_RW;
            }
        }
    }
    // Discard cached writable translations in the active directory.
    paging_load_directory(directory);
    return 0;
}

// Allocate + map stack_pages at USER_STACK_ADDR in proc's PD. Returns the
// first page's phys address (proc->user_stack convention) or 0 on OOM.
static uint32_t user_stack_map(process_t* proc, uint32_t stack_pages) {
    uint32_t stack_phys_base = 0;
    for (uint32_t i = 0; i < stack_pages; i++) {
        uint32_t phys = (uint32_t)pmm_alloc_page();
        if (!phys) return 0;
        if (map_page_for_directory((uint32_t*)proc->page_directory,
                                  USER_STACK_ADDR + i * PAGE_SIZE, phys,
                                  PAGE_RW | PAGE_USER) < 0) {
            pmm_free_page((void*)phys);
            return 0;
        }
        if (i == 0) stack_phys_base = phys;
    }
    return stack_phys_base;
}

// Build the POSIX/Linux initial stack contents (exit thunk, strings, auxv,
// envp, argv, argc) below the top of the mapped stack. Returns the initial
// user esp. Runs under the target PD — writes go through user VAs.
static uint32_t user_stack_init(process_t* proc, uint32_t stack_pages,
                                uint32_t entry_va,
                                const char* const* argv_strings,
                                const char* const* env_strings,
                                const linux_aux_t* linux);

uint32_t process_create_user_segments_ex(const char* name, const user_seg_t* segs, uint32_t nsegs,
                                         uint32_t entry_va, uint32_t stack_pages, uint32_t priority,
                                         const char* const* argv_strings,
                                         const char* const* env_strings,
                                         const linux_aux_t* linux) {
    // Find free process slot
    process_t* proc = 0;
    for (int i = 1; i < MAX_PROCESSES; i++) {
        if (processes[i].state == PROCESS_STATE_TERMINATED) {
            proc = &processes[i];
            break;
        }
    }

    if (!proc) { serial_write_string("CREATE_USER: no free slot\r\n"); return 0; }
    // TERMINATED-but-unreaped slot: free its leftover resources before reuse
    // (deferred release may not have run yet).
    if (proc->kernel_stack) process_release_resources(proc);
    if (!segs || nsegs == 0) return 0;
    if (stack_pages == 0) stack_pages = 1;
    if (stack_pages > 1024) stack_pages = 1024;       // Cap user stack at 4MB

    // pid 0 is the idle task's reserved identity — a corrupted next_pid must
    // never mint a pid-0 user process (it would be unkillable by pid).
    if (next_pid == 0) next_pid = 1;

    // Initialize process
    proc->pid = next_pid++;
    proc->state = PROCESS_STATE_READY;
    proc->priority = priority;
    proc->sleep_ticks = 0;
    proc->is_user = 1;
    proc->capabilities = 0;
    proc->app_id_valid = 0;
    proc->debug_owner = 0; proc->debug_stopped = proc->debug_step = 0;
    // Ring-3 selectors must carry RPL=3 or iret treats the frame as ring-0.
    proc->user_cs = CODE_USER_SEG | 3;
    proc->user_ss = DATA_USER_SEG | 3;
    proc->user_entry = entry_va;
    proc->heap_next_va = 0x40000000;   // user heap region start (1GB) — above the 256MB identity map and the linux mmap ceiling
    proc->cwd = 0;
    proc->console_win = 0;
    proc->stdin_eof = 0;
    proc->exit_code = -1;
    proc->parent_pid = 0;
    proc->sig_pending = 0;
    proc->sig_mask = 0;
    proc->alarm_deadline = 0;
    proc->tty_lflag = TTY_DEFAULT_LFLAG;
    memset(proc->sig_handlers, 0, sizeof(proc->sig_handlers));
    proc->is_thread = 0;
    proc->shared_pd_owner = 0;
    memset(proc->fd_table, 0, sizeof(proc->fd_table));
    proc->is_linux = linux ? 1 : 0;
    proc->tls_present = 0;
    proc->tls_base = 0;
    proc->tls_limit = 0;
    proc->linux_mmap_top = 0x40000000;   // linux.c L_MMAP_CEILING
    proc->linux_umask = 022;
    memset(proc->linux_mmaps, 0, sizeof(proc->linux_mmaps));
    // Seed FPU state with the fninit default control word — a zeroed FXSAVE
    // area would otherwise unmask all FPU exceptions on first FXRSTOR.
    // MXCSR (offset 24) gets the standard 0x1F80: round-nearest, all SSE
    // exceptions masked; MXCSR_MASK (offset 28) advertises a legal mask.
    memset(proc->fpu_state, 0, sizeof(proc->fpu_state));
    *(uint16_t*)proc->fpu_state = 0x037F;
    *(uint32_t*)(proc->fpu_state + 24) = 0x1F80;
    *(uint32_t*)(proc->fpu_state + 28) = 0xFFFF;
    // fd 0/1/2 = stdin/stdout/stderr console handles
    for (int i = 0; i < 3; i++) {
        proc->fd_table[i].in_use = 1;
        proc->fd_table[i].is_console = 1;
    }

    // Copy name
    if (name) {
        util_strlcpy(proc->name, name, PROCESS_NAME_LEN);
    } else {
        util_strlcpy(proc->name, "USER", PROCESS_NAME_LEN);
    }

    // Create separate address space for user process
    proc->page_directory = (uint32_t)paging_create_address_space();
    if (!proc->page_directory) {
        serial_write_string("CREATE_USER: address space alloc failed\r\n");
        proc->pid = 0;
        proc->state = PROCESS_STATE_TERMINATED;
        return 0;
    }

    // Switch to the new address space temporarily to map user pages.
    // Restore the CALLER's directory afterwards — for a SYS_SPAWN issued by a
    // ring-3 process that is its own user PD; restoring the kernel PD would
    // unmap the caller's code and fault on the return EIP.
    uint32_t* old_directory = (uint32_t*)process_get_page_directory();
    paging_load_directory((uint32_t*)proc->page_directory);

    // Map each segment at its declared vaddr; copy filesz, zero BSS.
    if (user_image_map(proc, segs, nsegs) < 0) goto fail_pd;

    // Allocate and map the user stack (stack_pages consecutive virtual pages)
    proc->user_stack = (uint8_t*)user_stack_map(proc, stack_pages);
    if (!proc->user_stack) goto fail_pd;

    proc->user_esp = user_stack_init(proc, stack_pages, entry_va,
                                   argv_strings, env_strings, linux);

    goto frame_setup;

fail_pd:
    serial_write_string("CREATE_USER: segment/stack page alloc failed\r\n");
    paging_load_directory(old_directory);
    paging_destroy_address_space((uint32_t*)proc->page_directory);
    proc->page_directory = 0;
    proc->pid = 0;
    proc->state = PROCESS_STATE_TERMINATED;
    return 0;

frame_setup:
    // Switch back to kernel directory
    paging_load_directory(old_directory);

    // Allocate kernel stack
    proc->kernel_stack = (uint8_t*)pmm_alloc_pages(4);
    if (!proc->kernel_stack) {
        serial_write_string("CREATE_USER: kernel stack alloc failed\r\n");
        // destroy frees the user pages (binary + stack) too
        paging_destroy_address_space((uint32_t*)proc->page_directory);
        proc->page_directory = 0;
        proc->user_stack = 0;
        proc->pid = 0;
        proc->state = PROCESS_STATE_TERMINATED;
        return 0;
    }

    // Set up the initial kernel-stack frame matching the interrupt epilogue:
    // popa (8 regs) -> add esp,8 (int/err) -> iret (eip/cs/eflags/esp/ss for
    // the ring-3 return). proc->esp points at the frame base (EDI slot).
    uint32_t* stack_top = (uint32_t*)(proc->kernel_stack + KERNEL_STACK_SIZE);

    *(--stack_top) = proc->user_ss;           // SS
    *(--stack_top) = proc->user_esp;          // ESP (user stack)
    *(--stack_top) = 0x202;                   // EFLAGS (IF=1, IOPL=0)
    *(--stack_top) = proc->user_cs;           // CS
    *(--stack_top) = proc->user_entry;        // EIP
    *(--stack_top) = 0;                       // err_code
    *(--stack_top) = 0;                       // int_no
    *(--stack_top) = 0;                       // EAX
    *(--stack_top) = 0;                       // ECX
    *(--stack_top) = 0;                       // EDX
    *(--stack_top) = 0;                       // EBX
    *(--stack_top) = 0;                       // ESP (popa skips this slot)
    stack_top -= 1;
    *stack_top = 0;                           // EBP — must not leak a kernel stack address into ring-3
    *(--stack_top) = 0;                       // ESI
    *(--stack_top) = 0;                       // EDI

    proc->esp = (uint32_t)stack_top;
    proc->ebp = (uint32_t)stack_top;
    proc->eip = (uint32_t)proc->user_entry;  // Set eip to user entry point

    // Add to ready queue
    process_enqueue(proc);

    return proc->pid;
}

static uint32_t user_stack_init(process_t* proc, uint32_t stack_pages,
                                uint32_t entry_va,
                                const char* const* argv_strings,
                                const char* const* env_strings,
                                const linux_aux_t* linux) {
    uint32_t user_stack_top = USER_STACK_ADDR + stack_pages * PAGE_SIZE;

    // Install a ring-3 exit thunk at the very top of the user stack.
    static const uint8_t exit_thunk[] = {
        0xB8, 0x0C, 0x00, 0x00, 0x00,  // mov eax, SYS_PROCESS_EXIT (12)
        0xCD, 0x80,                    // int 0x80
        0xF4,                          // hlt
        0xEB, 0xFE                     // jmp $
    };
    memcpy((void*)(user_stack_top - 16), exit_thunk, sizeof(exit_thunk));

    // Build the POSIX initial stack below the thunk:
    //   esp -> argc | argv[] | NULL | envp[] | NULL | auxv (AT_NULL)
    // with argv/env strings at the top of the stack region.
    uint32_t sp = user_stack_top - 16;         // under the thunk
    uint32_t argv_ptrs[32];
    uint32_t envp_ptrs[8];
    int argc = 0, envc = 0;

    // Copy strings downward, recording their addresses. sp must never
    // descend into the stack's lowest 8KB — the argv table below plus
    // the app's own initial frames need that room, and unchecked string
    // bytes could otherwise write past the mapped region entirely.
    const uint32_t sp_floor = USER_STACK_ADDR + 8192;
    if (argv_strings) {
        for (int i = 0; argv_strings[i] && argc < 31; i++) {
            uint32_t len = util_strlen(argv_strings[i]) + 1;
            if (len >= sp - sp_floor) break;
            sp -= len;
            memcpy((void*)sp, argv_strings[i], len);
            argv_ptrs[argc++] = sp;
        }
    }
    if (env_strings) {
        for (int i = 0; env_strings[i] && envc < 7; i++) {
            uint32_t len = util_strlen(env_strings[i]) + 1;
            if (len >= sp - sp_floor) break;
            sp -= len;
            memcpy((void*)sp, env_strings[i], len);
            envp_ptrs[envc++] = sp;
        }
    }

    // Linux guests get real auxv data placed with the strings: a copy of
    // the ELF phdr table (AT_PHDR) and 16 bytes of stack-guard entropy
    // (AT_RANDOM).
    uint32_t phdr_sp = 0, rand_sp = 0;
    if (linux) {
        extern volatile uint32_t timer_ticks;
        uint32_t phsz = linux->phnum * linux->phentsize;
        if (phsz > 4096) phsz = 4096;
        if (linux->phdrs && phsz) {
            sp -= phsz;
            memcpy((void*)sp, linux->phdrs, phsz);
            phdr_sp = sp;
        }
        sp -= 16;
        uint32_t* rnd = (uint32_t*)sp;
        rnd[0] = timer_ticks * 1103515245u + 12345u;
        rnd[1] = (uint32_t)sp ^ 0x9E3779B9u;
        rnd[2] = proc->pid * 2654435761u;
        rnd[3] = (uint32_t)linux->phdrs ^ (timer_ticks << 16);
        rand_sp = sp;
    }

    sp &= ~15u;                                 // 16-byte align the table

    // Push the aux vector (backwards; ends with AT_NULL pair).
    if (linux) {
        static const uint32_t auxv_keys[] = {
            3 /*AT_PHDR*/, 4 /*AT_PHENT*/, 5 /*AT_PHNUM*/,
            6 /*AT_PAGESZ*/, 9 /*AT_ENTRY*/, 11 /*AT_UID*/,
            12 /*AT_EUID*/, 13 /*AT_GID*/, 14 /*AT_EGID*/,
            16 /*AT_HWCAP*/, 17 /*AT_CLKTCK*/, 23 /*AT_SECURE*/,
            25 /*AT_RANDOM*/
        };
        const uint32_t auxv_vals[] = {
            phdr_sp, linux->phentsize, linux->phnum,
            4096, entry_va, 0, 0, 0, 0, 0, 100, 0, rand_sp
        };
        sp -= 4; *(uint32_t*)sp = 0;            // AT_NULL val
        sp -= 4; *(uint32_t*)sp = 0;            // AT_NULL key
        for (int i = (int)(sizeof(auxv_keys)/4) - 1; i >= 0; i--) {
            sp -= 4; *(uint32_t*)sp = auxv_vals[i];
            sp -= 4; *(uint32_t*)sp = auxv_keys[i];
        }
    } else {
        // auxv terminator only (AT_NULL, 0)
        sp -= 4; *(uint32_t*)sp = 0;                // auxv[0].val
        sp -= 4; *(uint32_t*)sp = 0;                // auxv[0].key = AT_NULL
    }
    sp -= 4; *(uint32_t*)sp = 0;                // envp NULL
    for (int i = envc - 1; i >= 0; i--) {
        sp -= 4; *(uint32_t*)sp = envp_ptrs[i];
    }
    sp -= 4; *(uint32_t*)sp = 0;                // argv NULL
    for (int i = argc - 1; i >= 0; i--) {
        sp -= 4; *(uint32_t*)sp = argv_ptrs[i];
    }
    sp -= 4; *(uint32_t*)sp = (uint32_t)argc;   // argc
    return sp;
}

// execve(): rebuild a running Linux process's user image in place. Every
// page in the user region [USER_BASE_ADDR, linux mmap ceiling) is torn down,
// the new ELF's PT_LOADs + a fresh stack are mapped, and the initial stack
// is rebuilt. pid/fd_table/cwd survive — that is what separates execve from
// spawn. Returns the new initial esp, or 0 on failure (caller's image is
// then gone, so the caller must kill the process).
uint32_t process_exec_replace(process_t* proc, const user_seg_t* segs,
                              uint32_t nsegs, uint32_t entry_va,
                              uint32_t stack_pages,
                              const char* const* argv_strings,
                              const char* const* env_strings,
                              const linux_aux_t* linux,
                              const char* new_name) {
    if (!proc || !proc->is_user) return 0;
    uint32_t* pdir = (uint32_t*)proc->page_directory;
    uint32_t* kdir = (uint32_t*)paging_get_kernel_directory();

    // Tear down user-region PDEs: free every present user PTE's frame and
    // the page-table frame itself. Shared kernel page tables (same PT phys
    // as the kernel PD's entry) are left untouched.
    for (uint32_t di = (USER_BASE_ADDR >> 22); di < 0x100; di++) {
        uint32_t pde = pdir[di];
        if (!(pde & PAGE_PRESENT)) continue;
        if ((pde & 0xFFFFF000) == (kdir[di] & 0xFFFFF000)) continue;
        uint32_t* pt = (uint32_t*)(pde & 0xFFFFF000);
        for (uint32_t ti = 0; ti < 1024; ti++) {
            if (pt[ti] & PAGE_PRESENT)
                pmm_free_page((void*)(pt[ti] & 0xFFFFF000));
        }
        pmm_free_page((void*)(pde & 0xFFFFF000));
        pdir[di] = 0;
    }

    // The teardown+remap happens under the CURRENTLY LOADED page directory:
    // the TLB still holds translations for the just-freed frames, and those
    // frames get reallocated below — stale entries would write through to
    // whoever owns the frame now. Reload CR3 to drop every non-global entry.
    paging_load_directory(pdir);

    if (user_image_map(proc, segs, nsegs) < 0) return 0;
    proc->user_stack = (uint8_t*)user_stack_map(proc, stack_pages);
    if (!proc->user_stack) return 0;

    // Reset per-image state; keep pid/parent/fds/cwd/console.
    proc->user_entry = entry_va;
    proc->heap_next_va = 0x40000000;
    proc->linux_mmap_top = 0x40000000;
    memset(proc->linux_mmaps, 0, sizeof(proc->linux_mmaps));
    proc->tls_present = 0;
    proc->tls_base = 0;
    proc->tls_limit = 0;
    proc->sig_pending = 0;
    proc->alarm_deadline = 0;
    proc->exit_code = -1;
    memset(proc->sig_handlers, 0, sizeof(proc->sig_handlers));  // exec: SIG_DFL
    if (new_name) util_strlcpy(proc->name, new_name, PROCESS_NAME_LEN);

    proc->user_esp = user_stack_init(proc, stack_pages, entry_va,
                                   argv_strings, env_strings, linux);
    // exec starts on a clean FPU — same defaults as process creation.
    memset(proc->fpu_state, 0, sizeof(proc->fpu_state));
    *(uint16_t*)proc->fpu_state = 0x037F;
    *(uint32_t*)(proc->fpu_state + 24) = 0x1F80;
    *(uint32_t*)(proc->fpu_state + 28) = 0xFFFF;
    return proc->user_esp;
}

// POSIX fd-table helpers — kernel-side management for SYS_* I/O calls.
int proc_fd_alloc(process_t* p) {
    if (!p) return -1;
    for (int i = 0; i < PROC_MAX_FDS; i++) {
        if (!p->fd_table[i].in_use) return i;
    }
    return -1;
}

void proc_close_all_fds(process_t* p) {
    extern void posix_fd_release(proc_fd_t*);
    if (!p) return;
    for (int i = 0; i < PROC_MAX_FDS; i++) {
        if (p->fd_table[i].in_use) posix_fd_release(&p->fd_table[i]);
    }
}

// Get current process
process_t* process_get_current(void) {
    return current_process;
}

// Yield CPU to another process
void process_yield(void) {
    // This will be called from interrupt context
    // The actual switch happens in process_switch
}

// Sleep for specified number of ticks
void process_sleep(uint32_t ticks) {
    if (current_process && ticks > 0) {
        current_process->sleep_ticks = ticks;
        current_process->state = PROCESS_STATE_BLOCKED;
    }
}

// Returns 1 while a process with this pid is still on the table (any state
// other than TERMINATED counts as alive).
int process_is_alive(uint32_t pid) {
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (processes[i].pid == pid && processes[i].state != PROCESS_STATE_TERMINATED)
            return 1;
    }
    return 0;
}

// --- Zombie exit records (SYS_WAIT) ---
// Zombie records must outlive every process exit that a parent might reap
// late — 16 was fewer than the boot self-test's process count and dropped
// statuses turned waitpid() into ESRCH. 128 records = 1KB of static state.
#define MAX_ZOMBIE_RECORDS 256
static struct { uint32_t pid; uint32_t ppid; int32_t code; }
        zombie_records[MAX_ZOMBIE_RECORDS];
static uint32_t zombie_count = 0;   // valid records, compact array

void process_record_exit(uint32_t pid, uint32_t ppid, int32_t code) {
    if (pid == 0) return;
    if (zombie_count == MAX_ZOMBIE_RECORDS) {
        // Full: drop the oldest record to make room.
        for (uint32_t i = 1; i < MAX_ZOMBIE_RECORDS; i++)
            zombie_records[i - 1] = zombie_records[i];
        zombie_count--;
    }
    zombie_records[zombie_count].pid = pid;
    zombie_records[zombie_count].ppid = ppid;
    zombie_records[zombie_count].code = code;
    zombie_count++;
}

int process_wait_status(uint32_t pid, int32_t* code) {
    for (uint32_t i = 0; i < zombie_count; i++) {
        if (zombie_records[i].pid == pid) {
            if (code) *code = zombie_records[i].code;
            // Consume the record — a wait must reap exactly once.
            zombie_records[i] = zombie_records[--zombie_count];
            return 0;
        }
    }
    {
        process_t* p = process_find_by_pid(pid);
        // A TERMINATED slot still carries its pid until reuse — treating
        // it as alive made wait() hang forever once the zombie record was
        // consumed or dropped (table overflow drops the oldest first).
        if (!p || p->state == PROCESS_STATE_TERMINATED) return -2;
        return -1;
    }
}

// waitpid(-1): reap ANY terminated child of ppid. Returns 0 + child's
// pid/code via out params, -1 if a live child exists (caller may block or
// EAGAIN on WNOHANG), -2 when the caller has no children at all (ECHILD).
int process_wait_status_any(uint32_t ppid, int32_t* code, uint32_t* pid_out) {
    for (uint32_t i = 0; i < zombie_count; i++) {
        if (zombie_records[i].ppid == ppid) {
            if (code) *code = zombie_records[i].code;
            if (pid_out) *pid_out = zombie_records[i].pid;
            zombie_records[i] = zombie_records[--zombie_count];
            return 0;
        }
    }
    for (int i = 1; i < MAX_PROCESSES; i++) {
        if (processes[i].parent_pid == ppid &&
            processes[i].state != PROCESS_STATE_TERMINATED &&
            processes[i].is_user)
            return -1;
    }
    return -2;
}

// Translate a user VA through an arbitrary page directory to a kernel-
// dereferenceable pointer (all RAM is identity-mapped below 128MB, so the
// PTE's physical address doubles as the kernel VA).
static uint32_t* pd_user_ptr(uint32_t pd, uint32_t va) {
    uint32_t pde = ((uint32_t*)pd)[va >> 22];
    if (!(pde & PAGE_PRESENT)) return 0;
    uint32_t pte = ((uint32_t*)(pde & 0xFFFFF000u))[(va >> 12) & 0x3FF];
    if (!(pte & PAGE_PRESENT)) return 0;
    return (uint32_t*)((pte & 0xFFFFF000u) | (va & 0xFFFu));
}

// futex(pd, uaddr): the caller blocks until futex_wake flips it READY.
// Waiters stay in the run queue while BLOCKED — the scheduler simply
// skips them. The (pd,uaddr) pair is the channel so waiters in unrelated
// address spaces can't collide on the same VA.
int futex_wait_current(uint32_t uaddr, uint32_t val) {
    process_t* cur = current_process;
    if (!cur) return -1;
    if (!user_mem_check((const void*)uaddr, 4)) return -14;
    if (*(volatile uint32_t*)uaddr != val) return -11;      // EAGAIN
    cur->futex_key = uaddr;
    cur->futex_pd = cur->page_directory;
    cur->state = PROCESS_STATE_BLOCKED;
    return 0;
}

int futex_wake(process_t* cur, uint32_t uaddr, int nwake) {
    uint32_t pd = cur ? cur->page_directory : 0;
    int n = 0;
    for (int i = 1; i < MAX_PROCESSES && n < nwake; i++) {
        process_t* p = &processes[i];
        if (p->state == PROCESS_STATE_BLOCKED &&
            p->futex_key == uaddr && p->futex_pd == pd) {
            p->futex_key = 0;
            p->futex_pd = 0;
            p->state = PROCESS_STATE_READY;
            n++;
        }
    }
    return n;
}

// Terminate a specific process slot. Only ring-3 processes are killable —
// kernel threads and the idle task carry the scheduler's fallback context.
static void process_terminate_proc(process_t* proc) {
    if (!proc || proc == &processes[0] || !proc->is_user) return;
    if (proc->state == PROCESS_STATE_TERMINATED) return;
    uint8_t is_current = (proc == current_process);

    // CLONE_CHILD_CLEARTID: musl pthread_join futex-waits on the tid word
    // inside the shared address space — write 0 and wake one waiter. The
    // write goes through the dying thread's own pd so it works whether or
    // not proc is the current context.
    if (proc->clear_child_tid && proc->page_directory) {
        uint32_t* w = pd_user_ptr(proc->page_directory, proc->clear_child_tid);
        if (w) *w = 0;
        for (int i = 1; i < MAX_PROCESSES; i++) {
            process_t* p = &processes[i];
            if (p->state == PROCESS_STATE_BLOCKED &&
                p->futex_key == proc->clear_child_tid &&
                p->futex_pd == proc->page_directory) {
                p->futex_key = 0;
                p->futex_pd = 0;
                p->state = PROCESS_STATE_READY;
                break;                                   // FUTEX_WAKE 1
            }
        }
        proc->clear_child_tid = 0;
    }

    // Remove it from the run queue first so the scheduler will not
    // consider a process that is already marked dead.
    process_unlink_from_queue(proc);

    // A group leader's death kills its threads — their stacks live in the
    // shared address space it owns.
    if (proc->is_user && !proc->shared_pd_owner && proc->page_directory) {
        for (int i = 1; i < MAX_PROCESSES; i++) {
            process_t* sib = &processes[i];
            if (sib != proc && sib->shared_pd_owner == proc->pid &&
                sib->state != PROCESS_STATE_TERMINATED) {
                sib->exit_code = -1;
                process_terminate_proc(sib);
            }
        }
    }

    // Release children stopped in the debugger if their owner exits.
    for (int i = 1; i < MAX_PROCESSES; ++i) {
        process_t* p = &processes[i];
        if (p->debug_owner == proc->pid) {
            p->debug_owner = 0; p->debug_step = 0;
            if (p->debug_stopped) { p->debug_stopped = 0; p->state = PROCESS_STATE_READY; }
        }
    }
    // Mark as terminated. Cleanup is deferred for the current process
    // until after the scheduler has switched away from it.
    proc->state = PROCESS_STATE_TERMINATED;
    process_record_exit(proc->pid, proc->parent_pid, proc->exit_code);
    // POSIX: the parent is notified of child termination (threads are not
    // children — their exit produces no SIGCHLD).
    if (proc->parent_pid && !proc->shared_pd_owner)
        sig_send(proc->parent_pid, SIGCHLD);

    if (!is_current) {
        process_release_resources(proc);
    }
}

// Terminate a process
void process_terminate(uint32_t pid) {
    // The idle task (pid 0) and kernel threads are not terminable — killing
    // them would free the context the scheduler falls back to.
    if (pid == 0) return;
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (processes[i].pid == pid && processes[i].state != PROCESS_STATE_TERMINATED) {
            process_terminate_proc(&processes[i]);
            break;
        }
    }
}

// Kill current process. The pid==0 guard protects the idle task — it is
// identified by slot, not pid, because a partially-constructed or
// corrupted user process may carry pid 0 while still being schedulable.
void process_kill_current(void) {
    if (current_process && current_process != &processes[0]) {
        serial_write_string("PROC: exit pid=");
        serial_write_hex(current_process->pid);
        serial_write_string(" name=");
        serial_write_string(current_process->name);
        serial_write_string("\r\n");
        process_terminate_proc(current_process);
    }
}

// Switch to next ready process. Returns the interrupt-frame pointer the
// epilogue should resume on (the incoming frame when not switching, or the
// saved frame of the next process).
uint32_t process_switch(registers_t* regs) {
    process_t* previous = current_process;

    // Save the outgoing context. regs points at the machine frame on this
    // process's kernel stack; keeping the pointer is sufficient to resume it.
    if (previous) {
        previous->esp = (uint32_t)regs;
        previous->ebp = regs->ebp;
        previous->eip = regs->eip;
        if (previous->is_user && (regs->cs & 3) == 3) {
            previous->user_esp = regs->useresp;
        }
        if (previous->state == PROCESS_STATE_RUNNING) {
            previous->state = PROCESS_STATE_READY;
        }
        // Save FPU/SSE context for user processes (kernel code never uses FPU).
        if (previous->is_user) {
            __asm__ volatile("fxsave %0" : "=m"(previous->fpu_state));
        }
    }
    // Find next ready process
    process_t* next = 0;
    process_t* iter = ready_queue;

    // Sleep countdown is handled per-tick in scheduler_tick; here we only
    // pick the next READY process.
    while (iter) {
        if (iter->state == PROCESS_STATE_READY) {
            // Fault-isolation guard: a saved frame on an unmapped page
            // would triple-fault on resume (popa/iret on a bad stack).
            // Skip such a process rather than take the machine down.
            {
                uint32_t* kpd = (uint32_t*)paging_get_kernel_directory();
                uint32_t pde = kpd[iter->esp >> 22];
                int mapped = 0;
                if (pde & 1) {
                    mapped = ((uint32_t*)(pde & 0xFFFFF000))[(iter->esp >> 12) & 0x3FF] & 1;
                }
                if (iter->esp && !mapped) {
                    static int skipdbg = 0;
                    if (skipdbg++ < 20) {
                        serial_write_string("SCHED-SKIP pid=");
                        serial_write_hex(iter->pid);
                        serial_write_string(" esp=");
                        serial_write_hex(iter->esp);
                        serial_write_string("\r\n");
                    }
                    iter = iter->next;
                    continue;
                }
            }
            next = iter;
            // Round-robin: unlink the picked process and re-append at tail.
            {
                uint32_t f = irq_save();
                process_unlink_from_queue(iter);
                iter->next = 0;
                if (!ready_queue) {
                    ready_queue = iter;
                } else {
                    process_t* tail = ready_queue;
                    while (tail->next) tail = tail->next;
                    tail->next = iter;
                }
                irq_restore(f);
            }
            break;
        }

        iter = iter->next;
    }
    // If no ready process, use idle process
    if (!next) {
        if (previous && previous->state != PROCESS_STATE_TERMINATED) {
            next = previous;
        } else {
            next = &processes[0]; // Idle process
        }
    }

    // Release resources of dead processes. The outgoing process is excluded:
    // we are still executing on its kernel stack until the epilogue swaps.
    for (int i = 1; i < MAX_PROCESSES; i++) {
        process_t* p = &processes[i];
        if (p->state == PROCESS_STATE_TERMINATED && p->kernel_stack &&
            p != previous && p != next) {
            process_release_resources(p);
        }
    }
    if (next == previous) {
        next->state = PROCESS_STATE_RUNNING;
        return (uint32_t)regs;
    }

    current_process = next;
    current_process->state = PROCESS_STATE_RUNNING;
    current_pid = current_process->pid;

    // Restore the incoming process's FPU/SSE state.
    if (next->is_user) {
        __asm__ volatile("fxrstor %0" :: "m"(next->fpu_state));
    }




    if (next->page_directory) {
        paging_load_directory((uint32_t*)next->page_directory);
    }

    // Ring-3 -> ring-0 transitions land on the current process's kernel stack.
    if (next->is_user && next->kernel_stack) {
        tss_set_kernel_stack((uint32_t)next->kernel_stack + KERNEL_STACK_SIZE);
    }

    // Linux guests keep a TLS descriptor in GDT[7] (set_thread_area/%gs);
    // refresh it on every switch so %gs tracks the running process. Editing
    // the GDT entry alone is NOT enough: the CPU caches the descriptor in
    // %gs's hidden part, and pusha/popa-based context switches never reload
    // segment registers. Without an explicit reload a resumed guest keeps
    // the previous owner's cached base — musl's `call *%gs:0x10` syscall
    // stub then reads another process's TCB and jumps to garbage.
    if (next->is_user) {
        gdt_set_tls(next->tls_present, next->tls_base, next->tls_limit);
        if (next->is_linux && next->tls_present)
            __asm__ volatile("mov $0x3B, %%ax\n\tmov %%ax, %%gs" ::: "ax");
    }

    return next->esp;
}


uint32_t process_get_page_directory(void) {
    if (current_process && current_process->page_directory) {
        return current_process->page_directory;
    }
    return (uint32_t)paging_get_kernel_directory();
}

// Scheduler tick (called from timer interrupt)
void scheduler_tick(void) {
    // Just update sleep times and process states
    // Actual process switching is handled by timer_handler
    process_t* iter = ready_queue;
    while (iter) {
        if (iter->state == PROCESS_STATE_BLOCKED && iter->sleep_ticks > 0) {
            iter->sleep_ticks--;
            if (iter->sleep_ticks == 0) {
                iter->state = PROCESS_STATE_READY;
            }
        }
        iter = iter->next;
    }
    // Signal deadlines (SIGALRM) and deferred SIGKILL reaping.
    sig_tick();
}

// ---------------- fork / threads ----------------

extern void posix_fd_dup(proc_fd_t* fd);

// Shared helper: claim a free process slot and fill in the identity fields
// common to fork children and threads.
static process_t* process_alloc_slot(uint32_t parent_pid, int is_thread) {
    process_t* proc = 0;
    for (int i = 1; i < MAX_PROCESSES; i++) {
        if (processes[i].state == PROCESS_STATE_TERMINATED) {
            proc = &processes[i];
            break;
        }
    }
    if (!proc) return 0;
    // A TERMINATED slot may not have been reaped yet — release its fds,
    // stacks and page directory now so the memset below doesn't leak the
    // pipe/socket ends the dead process still holds.
    if (proc->kernel_stack) process_release_resources(proc);
    if (next_pid == 0) next_pid = 1;
    proc->pid = next_pid++;
    proc->state = PROCESS_STATE_READY;
    proc->sleep_ticks = 0;
    proc->is_user = 1;
    proc->capabilities = 0;
    proc->app_id_valid = 0;
    proc->debug_owner = 0; proc->debug_stopped = proc->debug_step = 0;
    proc->is_thread = (uint8_t)is_thread;
    proc->shared_pd_owner = 0;
    proc->user_cs = CODE_USER_SEG | 3;
    proc->user_ss = DATA_USER_SEG | 3;
    proc->exit_code = -1;
    proc->parent_pid = parent_pid;
    proc->stdin_eof = 0;
    proc->cwd = 0;
    proc->console_win = 0;
    proc->sig_pending = 0;
    proc->alarm_deadline = 0;
    proc->tty_lflag = TTY_DEFAULT_LFLAG;
    proc->is_linux = 0;
    proc->tls_present = 0;
    proc->tls_base = 0;
    proc->tls_limit = 0;
    proc->linux_mmap_top = 0x40000000;
    proc->linux_umask = 022;
    memset(proc->linux_mmaps, 0, sizeof(proc->linux_mmaps));
    proc->futex_key = 0;
    proc->futex_pd = 0;
    proc->clear_child_tid = 0;
    memset(proc->fd_table, 0, sizeof(proc->fd_table));
    memset(proc->sig_handlers, 0, sizeof(proc->sig_handlers));
    memset(proc->fpu_state, 0, sizeof(proc->fpu_state));
    return proc;
}

// fork(): duplicate the calling user process. The child gets a private copy
// of every user page, a copy of the syscall frame (eax forced to 0), the fd
// table, signal mask/handlers (pending cleared), and the same cwd/console.
uint32_t process_fork(registers_t* regs) {
    process_t* parent = current_process;
    if (!parent || !parent->is_user) return (uint32_t)-1;
    if (!regs || (regs->cs & 3) != 3) return (uint32_t)-1;

    process_t* child = process_alloc_slot(parent->pid, 0);
    if (!child) return (uint32_t)-11;                   // -EAGAIN

    child->page_directory = (uint32_t)paging_create_address_space();
    if (!child->page_directory) {
        child->state = PROCESS_STATE_TERMINATED;
        child->pid = 0;
        return (uint32_t)-12;                           // -ENOMEM
    }

    // Copy every user-mode page in the parent's address space: iterate the
    // PD's private page tables (skip kernel/shared mappings), allocate a new
    // physical page per user PTE, memcpy through the identity-mapped phys
    // address. We run under the parent's PD so source VAs read directly.
    uint32_t* pdir = (uint32_t*)parent->page_directory;
    uint32_t* kdir = (uint32_t*)paging_get_kernel_directory();
    uint32_t copied = 0;
    for (uint32_t di = 4; di < 1024; di++) {
        uint32_t pde = pdir[di];
        if (!(pde & PAGE_PRESENT)) continue;
        if ((pde & 0xFFFFF000) == (kdir[di] & 0xFFFFF000)) continue; // shared kernel PT
        uint32_t* pt = (uint32_t*)(pde & 0xFFFFF000);
        for (uint32_t ti = 0; ti < 1024; ti++) {
            uint32_t pte = pt[ti];
            if (!(pte & PAGE_PRESENT) || !(pte & PAGE_USER)) continue;
            uint32_t va = (di << 22) | (ti << 12);
            uint32_t np = (uint32_t)pmm_alloc_page();
            if (!np) {
                paging_destroy_address_space((uint32_t*)child->page_directory);
                child->page_directory = 0;
                child->state = PROCESS_STATE_TERMINATED;
                child->pid = 0;
                serial_write_string("FORK: out of pages\r\n");
                return (uint32_t)-12;                   // -ENOMEM
            }
            memcpy((void*)np, (const void*)va, PAGE_SIZE);
            if (map_page_for_directory((uint32_t*)child->page_directory,
                                       va, np, pte & 0xFFF) < 0) {
                pmm_free_page((void*)np);
                paging_destroy_address_space((uint32_t*)child->page_directory);
                child->page_directory = 0;
                child->state = PROCESS_STATE_TERMINATED;
                child->pid = 0;
                return (uint32_t)-12;
            }
            copied++;
        }
    }

    // Kernel stack + copied syscall frame. The child resumes right after
    // its int 0x80 with eax = 0 — that's how userland sees fork()==0.
    child->kernel_stack = (uint8_t*)pmm_alloc_pages(4);
    if (!child->kernel_stack) {
        paging_destroy_address_space((uint32_t*)child->page_directory);
        child->page_directory = 0;
        child->state = PROCESS_STATE_TERMINATED;
        child->pid = 0;
        return (uint32_t)-12;
    }
    registers_t* cfr = (registers_t*)((uint8_t*)child->kernel_stack +
                                    KERNEL_STACK_SIZE - sizeof(registers_t));
    memcpy(cfr, regs, sizeof(registers_t));
    cfr->eax = 0;
    child->esp = (uint32_t)cfr;
    child->ebp = cfr->ebp;
    child->eip = cfr->eip;

    // Inherit identity/state; pending signals do not survive a fork.
    util_strlcpy(child->name, parent->name, PROCESS_NAME_LEN);
    child->user_esp = regs->useresp;
    child->user_entry = parent->user_entry;
    child->user_stack = parent->user_stack;
    child->heap_next_va = parent->heap_next_va;
    child->capabilities = parent->capabilities;
    memcpy(child->app_id, parent->app_id, sizeof(child->app_id));
    child->app_id_valid = parent->app_id_valid;
    child->cwd = parent->cwd;
    child->console_win = parent->console_win;
    child->stdin_eof = parent->stdin_eof;
    child->priority = parent->priority;
    child->sig_mask = parent->sig_mask;
    child->tty_lflag = parent->tty_lflag;               // inherit termios across fork
    memcpy(child->sig_handlers, parent->sig_handlers, sizeof(child->sig_handlers));
    memcpy(child->fd_table, parent->fd_table, sizeof(child->fd_table));
    for (int i = 0; i < PROC_MAX_FDS; i++)
        posix_fd_dup(&child->fd_table[i]);   // copied pipe ends need counted
    // Linux ABI state: personality, TLS slot contents (the pages were copied
    // above so the TCB bytes came along), the mmap arena bookkeeping, umask.
    child->is_linux = parent->is_linux;
    child->tls_present = parent->tls_present;
    child->tls_base = parent->tls_base;
    child->tls_limit = parent->tls_limit;
    child->linux_mmap_top = parent->linux_mmap_top;
    child->linux_umask = parent->linux_umask;
    memcpy(child->linux_mmaps, parent->linux_mmaps, sizeof(child->linux_mmaps));
    __asm__ volatile("fxsave %0" : "=m"(child->fpu_state)); // parent's live state

    serial_write_string("FORK: pid=");
    serial_write_hex(child->pid);
    serial_write_string(" pages=");
    serial_write_hex(copied);
    serial_write_string("\r\n");
    process_enqueue(child);
    return child->pid;
}

// SYS_THREAD_CREATE: new schedulable slot sharing the caller's address
// space. The user call frame ([ret=tramp][arg]+thunk) is written onto the
// supplied stack top in the shared space.
uint32_t process_thread_create(uint32_t entry_va, uint32_t arg, uint32_t ustack_top) {
    process_t* parent = current_process;
    if (!parent || !parent->is_user) return (uint32_t)-1;
    if (!user_mem_check((const void*)(ustack_top - 32), 32)) return (uint32_t)-14;

    process_t* th = process_alloc_slot(parent->pid, 1);
    if (!th) return (uint32_t)-11;
    th->capabilities = parent->capabilities;
    memcpy(th->app_id, parent->app_id, sizeof(th->app_id));
    th->app_id_valid = parent->app_id_valid;
    th->shared_pd_owner = parent->pid;
    th->page_directory = parent->page_directory;        // shared, not owned
    th->user_cs = parent->user_cs;
    th->user_ss = parent->user_ss;
    th->user_entry = entry_va;
    th->heap_next_va = parent->heap_next_va;
    th->cwd = parent->cwd;
    th->console_win = parent->console_win;
    th->stdin_eof = parent->stdin_eof;
    th->priority = parent->priority;
    th->sig_mask = parent->sig_mask;
    th->is_linux = parent->is_linux;       // threads keep the parent's ABI
    th->tls_present = parent->tls_present;
    th->tls_base = parent->tls_base;
    th->tls_limit = parent->tls_limit;
    th->linux_mmap_top = parent->linux_mmap_top;
    th->linux_umask = parent->linux_umask;
    memcpy(th->sig_handlers, parent->sig_handlers, sizeof(th->sig_handlers));
    memcpy(th->fd_table, parent->fd_table, sizeof(th->fd_table));
    for (int i = 0; i < PROC_MAX_FDS; i++)
        posix_fd_dup(&th->fd_table[i]);      // copied pipe ends need counted
    util_strlcpy(th->name, parent->name, PROCESS_NAME_LEN);
    __asm__ volatile("fxsave %0" : "=m"(th->fpu_state));

    th->kernel_stack = (uint8_t*)pmm_alloc_pages(4);
    if (!th->kernel_stack) {
        th->state = PROCESS_STATE_TERMINATED;
        th->pid = 0;
        return (uint32_t)-12;
    }

    // Thread-exit thunk on the user stack: mov ebx,eax; mov eax,12 (EXIT); int80.
    static const uint8_t thunk[] = {
        0x89, 0xC3,                    // mov ebx, eax   (return value -> exit code)
        0xB8, 0x0C, 0x00, 0x00, 0x00,  // mov eax, SYS_PROCESS_EXIT
        0xCD, 0x80                     // int 0x80
    };
    uint32_t esp0 = (ustack_top - 32) & ~15u;
    uint32_t* f = (uint32_t*)esp0;
    f[0] = esp0 + 8;                                  // ret addr -> thunk
    f[1] = arg;                                       // arg
    memcpy((void*)(esp0 + 8), thunk, sizeof(thunk));
    th->user_esp = esp0;

    // Initial kernel-stack frame (same shape as process_create_user_segments).
    uint32_t* sp = (uint32_t*)(th->kernel_stack + KERNEL_STACK_SIZE);
    *(--sp) = th->user_ss;
    *(--sp) = esp0;
    *(--sp) = 0x202;
    *(--sp) = th->user_cs;
    *(--sp) = entry_va;
    *(--sp) = 0;
    *(--sp) = 0;
    *(--sp) = 0;                                       // EAX
    *(--sp) = 0;
    *(--sp) = 0;
    *(--sp) = 0;
    *(--sp) = 0;                                       // ESP (popa skips)
    sp -= 1;
    *sp = (uint32_t)sp;                                // EBP
    *(--sp) = 0;
    *(--sp) = 0;
    th->esp = (uint32_t)sp;
    th->ebp = (uint32_t)sp;
    th->eip = entry_va;

    process_enqueue(th);
    return th->pid;
}

// clone(CLONE_VM|CLONE_THREAD): a thread in the caller's address space.
// Unlike process_thread_create there is no trampoline — the child resumes
// at the same eip as the parent with eax=0 and esp=child_stack, exactly
// like fork; musl's __clone wrapper pops fn/arg off that stack itself.
uint32_t process_clone_thread(registers_t* regs, uint32_t flags,
                              uint32_t child_stack, uint32_t ptid,
                              uint32_t tls_va, uint32_t ctid) {
    process_t* parent = current_process;
    if (!parent || !parent->is_user) return (uint32_t)-1;
    process_t* th = process_alloc_slot(parent->pid, 1);
    if (!th) return (uint32_t)-11;
    th->capabilities = parent->capabilities;
    memcpy(th->app_id, parent->app_id, sizeof(th->app_id));
    th->app_id_valid = parent->app_id_valid;
    th->shared_pd_owner = parent->pid;
    th->page_directory = parent->page_directory;        // CLONE_VM: shared
    th->user_cs = parent->user_cs;
    th->user_ss = parent->user_ss;
    th->user_entry = parent->user_entry;
    th->user_stack = parent->user_stack;
    th->user_esp = child_stack;
    th->heap_next_va = parent->heap_next_va;
    th->cwd = parent->cwd;
    th->console_win = parent->console_win;
    th->stdin_eof = parent->stdin_eof;
    th->priority = parent->priority;
    th->sig_mask = parent->sig_mask;
    th->is_linux = parent->is_linux;
    th->linux_mmap_top = parent->linux_mmap_top;
    th->linux_umask = parent->linux_umask;
    memcpy(th->linux_mmaps, parent->linux_mmaps, sizeof(th->linux_mmaps));
    th->tls_present = parent->tls_present;
    th->tls_base = parent->tls_base;
    th->tls_limit = parent->tls_limit;
    memcpy(th->sig_handlers, parent->sig_handlers, sizeof(th->sig_handlers));
    memcpy(th->fd_table, parent->fd_table, sizeof(th->fd_table));
    for (int i = 0; i < PROC_MAX_FDS; i++)
        posix_fd_dup(&th->fd_table[i]);
    util_strlcpy(th->name, parent->name, PROCESS_NAME_LEN);
    __asm__ volatile("fxsave %0" : "=m"(th->fpu_state));

    th->kernel_stack = (uint8_t*)pmm_alloc_pages(4);
    if (!th->kernel_stack) {
        th->state = PROCESS_STATE_TERMINATED;
        th->pid = 0;
        return (uint32_t)-12;
    }

    // Copy the caller's syscall frame — the child comes back from its own
    // int 0x80 with eax=0 on the new stack.
    registers_t* cfr = (registers_t*)((uint8_t*)th->kernel_stack +
                                    KERNEL_STACK_SIZE - sizeof(registers_t));
    memcpy(cfr, regs, sizeof(registers_t));
    cfr->eax = 0;
    cfr->useresp = child_stack;
    th->esp = (uint32_t)cfr;
    th->ebp = cfr->ebp;
    th->eip = cfr->eip;

    // CLONE_SETTLS: user_desc {entry,base,limit,flags} — same layout musl
    // passes to set_thread_area; installed on the child's %gs slot.
    if (flags & 0x00080000u) {
        uint32_t d[4] = {0, 0, 0, 0};
        if (copy_from_user(d, (const void*)tls_va, sizeof(d)) ||
            copy_from_user(d, (const void*)tls_va, 12)) {
            uint32_t limit = d[2];
            if (!(d[3] & 0x10)) limit = (limit + 4095u) >> 12;
            th->tls_base = d[1];
            th->tls_limit = limit;
            th->tls_present = 1;
        }
    }
    // CLONE_PARENT_SETTID / CLONE_CHILD_SETTID — same pd, both writes land.
    if (flags & 0x00100000u)
        copy_to_user((void*)ptid, &th->pid, 4);
    if (flags & 0x01000000u)
        copy_to_user((void*)ctid, &th->pid, 4);
    // CLONE_CHILD_CLEARTID — the pthread_join rendezvous: on exit the
    // kernel writes 0 to *ctid and wakes one futex waiter on it.
    if (flags & 0x00200000u)
        th->clear_child_tid = ctid;

    process_enqueue(th);
    return th->pid;
}
