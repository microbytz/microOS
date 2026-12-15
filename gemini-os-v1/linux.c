// linux.c — Linux i386 syscall personality for Gemini OS.
//
// Static i386 Linux binaries (musl/uClibc) issue int 0x80 with the Linux
// syscall number in eax and args in ebx, ecx, edx, esi, edi, ebp. Gemini's
// own ABI uses the same vector and arg order but different numbers, so
// process_t.is_linux routes here from syscall_dispatcher.
//
// linux_dispatch returns:
//   nonzero  — call handled; value is the esp the interrupt epilogue should
//              resume on (signal_on_return(regs) or process_switch(regs)).
//   0        — regs->eax was rewritten to the equivalent Gemini syscall and
//              the regular dispatcher switch should handle it. Used when the
//              Gemini and Linux arg layouts already match exactly.
//
// Design constraints:
//   - Static binaries only (elf.c rejects PT_INTERP).
//   - The /APPDATA write sandbox applies unchanged (sysimp_open enforces it).
//   - Linux errno values match the kernel's existing negative-errno returns.
//   - No fork: fork/vfork/clone/execve return -ENOSYS. BusyBox applets that
//     exec via spawn are unaffected only when busybox is invoked directly
//     ("BUSYBOX ls"), which needs no fork.

#include <stdint.h>
#include "process.h"
#include "fs.h"
#include "util.h"
#include "syscall.h"
#include "pmm.h"
#include "paging.h"
#include "tss.h"
#include "signal.h"
#include "elf.h"

extern volatile uint32_t timer_ticks;
extern void posix_fd_release(proc_fd_t*);
extern void console_window_write(void*, const char*, uint32_t);

// Linux i386 syscall numbers (subset).
enum {
    L_exit = 1, L_fork = 2, L_read = 3, L_write = 4, L_open = 5, L_close = 6,
    L_waitpid = 7, L_creat = 8, L_link = 9, L_unlink = 10, L_execve = 11,
    L_chdir = 12, L_time = 13, L_mknod = 14, L_chmod = 15, L_lchown = 16,
    L_lseek = 19, L_getpid = 20, L_mount = 21, L_getuid = 24, L_ptrace = 26,
    L_pause = 29, L_utime = 30, L_access = 33, L_nice = 34, L_sync = 36,
    L_kill = 37, L_rename = 38, L_mkdir = 39, L_rmdir = 40, L_dup = 41,
    L_pipe = 42, L_times = 43, L_brk = 45, L_setgid = 46, L_getgid = 47,
    L_geteuid = 49, L_getegid = 50, L_ioctl = 54, L_fcntl = 55,
    L_setpgid = 57, L_umask = 60, L_dup2 = 63, L_getppid = 64, L_getpgrp = 65,
    L_setsid = 66, L_alarm = 27, L_getitimer = 105, L_setitimer = 104,
    L_getrlimit = 76, L_setrlimit = 75, L_getrusage = 77, L_gettimeofday = 78,
    L_settimeofday = 79, L_getgroups = 80, L_symlink = 83, L_readlink = 85,
    L_munmap = 91, L_truncate = 92, L_ftruncate = 93, L_fchmod = 94,
    L_fchown = 95, L_getpriority = 96, L_setpriority = 97, L_statfs = 99,
    L_socketcall = 102, L_syslog = 103, L_stat = 106, L_lstat = 107,
    L_fstat = 108, L_sysinfo = 116, L_fsync = 118, L_clone = 120,
    L_uname = 122, L_modify_ldt = 123, L_mprotect = 125,
    L_sigprocmask = 126, L_getpgid = 132, L_fchdir = 133, L_personality = 136,
    L_llseek = 140, L_getdents = 141, L_select = 142, L_flock = 143,
    L_readv = 145, L_writev = 146, L_getsid = 147, L_fdatasync = 148,
    L_nanosleep = 162, L_mremap = 163, L_poll = 168, L_setresgid = 170,
    L_prctl = 172, L_rt_sigreturn = 173, L_rt_sigaction = 174,
    L_rt_sigprocmask = 175, L_rt_sigpending = 176, L_rt_sigsuspend = 179,
    L_pread64 = 180, L_pwrite64 = 181, L_chown = 182, L_getcwd = 183,
    L_sigaltstack = 186, L_sendfile = 187, L_vfork = 190, L_ugetrlimit = 191,
    L_sendfile64 = 239,
    L_mmap2 = 192,
    L_truncate64 = 193, L_ftruncate64 = 194, L_stat64 = 195, L_lstat64 = 196,
    L_fstat64 = 197, L_getuid32 = 199, L_getgid32 = 200, L_geteuid32 = 201,
    L_getegid32 = 202, L_getgroups32 = 205, L_getresuid32 = 209,
    L_getresgid32 = 211, L_chown32 = 212, L_getdents64 = 220, L_fcntl64 = 221,
    L_gettid = 224, L_futex = 240, L_sched_getaffinity = 242,
    L_epoll_create = 254, L_epoll_ctl = 255, L_epoll_wait = 256,
    L_set_thread_area = 243, L_get_thread_area = 244, L_exit_group = 252,
    L_set_tid_address = 258, L_clock_gettime = 265, L_clock_getres = 266,
    L_statfs64 = 268, L_fstatfs64 = 269, L_tgkill = 270, L_utimes = 271,
    L_openat = 295, L_mkdirat = 296, L_mknodat = 297, L_fchownat = 298,
    L_futimesat = 299, L_fstatat64 = 300, L_unlinkat = 301, L_renameat = 302,
    L_linkat = 303, L_symlinkat = 304, L_readlinkat = 305, L_fchmodat = 306,
    L_faccessat = 307, L_set_robust_list = 311, L_utimensat = 320,
    L_dup3 = 330, L_pipe2 = 331, L_prlimit64 = 340, L_getrandom = 355,
    L_statx = 383
};

#define L_AT_FDCWD (-100)

// Linux i386 struct stat64 (musl uses stat64/fstat64/fstatat64).
typedef struct __attribute__((packed)) {
    uint64_t st_dev;
    uint8_t  __pad0[4];
    uint32_t __st_ino;
    uint32_t st_mode;
    uint32_t st_nlink;
    uint32_t st_uid;
    uint32_t st_gid;
    uint64_t st_rdev;
    uint8_t  __pad3[4];
    int64_t  st_size;
    uint32_t st_blksize;
    uint64_t st_blocks;
    uint32_t st_atime, st_atime_nsec;
    uint32_t st_mtime, st_mtime_nsec;
    uint32_t st_ctime, st_ctime_nsec;
    uint64_t st_ino;
} lin_stat64_t;

#define L_S_IFREG 0100000
#define L_S_IFDIR 0040000
#define L_S_IFCHR 0020000

// mmap region: top-down under 0x40000000, well clear of the user image
// (0x08000000), stack (0x08800000) and heap (0x40000000-0x42000000).
#define L_MMAP_CEILING 0x40000000u
#define L_MMAP_FLOOR   0x10000000u
#define L_SCRATCH_VA   0x44000000u   // one transient sendfile page; outside mmap+heap

// The PIT is never reprogrammed, so timer_ticks runs at the BIOS default
// ~18.2 Hz (same 18-ticks-per-second constant syscall.c uses for alarm()).
#define LIN_TICK_HZ   18u
#define LIN_TICK_NSEC 55555556u   // ~1/18 s in ns
#define LIN_TICK_USEC 55556u      // ~1/18 s in us

static int32_t lin_err(int32_t e) { return -e; }

// Fetch a user path and resolve *at-style: relative paths resolve against
// dirfd's directory (or cwd for AT_FDCWD); absolute paths ignore dirfd.
// Temporarily swaps cur->cwd for the resolve — the syscall context is
// single-threaded so this is safe.
static fs_node_t* lin_resolve_at(process_t* cur, int32_t dirfd, const char* path) {
    fs_node_t* save = 0;
    if (path[0] != '/' && dirfd != L_AT_FDCWD) {
        if (dirfd < 0 || dirfd >= PROC_MAX_FDS) return 0;
        proc_fd_t* f = &cur->fd_table[dirfd];
        if (!f->in_use || f->is_console || f->is_pipe) return 0;
        fs_node_t* d = fs_node_from_handle(f->node_handle);
        if (!d || d->type != FS_DIRECTORY) return 0;
        save = cur->cwd;
        cur->cwd = d;
    }
    fs_node_t* r = resolve_user_path(cur, path);
    if (save) cur->cwd = save;
    return r;
}

static fs_node_t* lin_parent_at(process_t* cur, int32_t dirfd, const char* path,
                                char* leaf, int leaf_max) {
    fs_node_t* save = 0;
    if (path[0] != '/' && dirfd != L_AT_FDCWD) {
        if (dirfd < 0 || dirfd >= PROC_MAX_FDS) return 0;
        proc_fd_t* f = &cur->fd_table[dirfd];
        if (!f->in_use || f->is_console || f->is_pipe) return 0;
        fs_node_t* d = fs_node_from_handle(f->node_handle);
        if (!d || d->type != FS_DIRECTORY) return 0;
        save = cur->cwd;
        cur->cwd = d;
    }
    fs_node_t* r = resolve_user_parent(cur, path, leaf, leaf_max);
    if (save) cur->cwd = save;
    return r;
}

// openat with dirfd handled via the same cwd swap.
static int32_t lin_openat(process_t* cur, int32_t dirfd, const char* path,
                          uint32_t flags) {
    fs_node_t* save = 0;
    if (path[0] != '/' && dirfd != L_AT_FDCWD) {
        if (dirfd < 0 || dirfd >= PROC_MAX_FDS) return lin_err(9);   // EBADF
        proc_fd_t* f = &cur->fd_table[dirfd];
        if (!f->in_use || f->is_console || f->is_pipe) return lin_err(9);
        fs_node_t* d = fs_node_from_handle(f->node_handle);
        if (!d || d->type != FS_DIRECTORY) return lin_err(20);        // ENOTDIR
        save = cur->cwd;
        cur->cwd = d;
    }
    int32_t r = sysimp_open(cur, path, flags);
    if (save) cur->cwd = save;
    return r;
}

// Legacy Linux i386 struct stat (oldstat) — 64 bytes. stat/lstat/fstat
// (calls 106/107/108) must NOT get the 96-byte stat64: glibc-era binaries
// allocate exactly 64 bytes, so a stat64 write would smash their stack.
typedef struct __attribute__((packed)) {
    uint32_t st_dev;
    uint32_t st_ino;
    uint16_t st_mode;
    uint16_t st_nlink;
    uint16_t st_uid;
    uint16_t st_gid;
    uint32_t st_rdev;
    int32_t  st_size;
    uint32_t st_blksize;
    uint32_t st_blocks;
    uint32_t st_atime;
    uint32_t st_atime_nsec;
    uint32_t st_mtime;
    uint32_t st_mtime_nsec;
    uint32_t st_ctime;
    uint32_t st_ctime_nsec;
    uint32_t __unused4;
    uint32_t __unused5;
} lin_stat_t;

static void lin_fill_stat64(lin_stat64_t* s, fs_node_t* n) {
    memset(s, 0, sizeof(*s));
    s->st_nlink = 1;
    s->st_blksize = 4096;
    if (n->type == FS_DIRECTORY) {
        s->st_mode = L_S_IFDIR | 0755;
    } else {
        s->st_mode = L_S_IFREG | 0644;
        s->st_size = n->size;
        s->st_blocks = (n->size + 511) / 512;
    }
    s->st_ino = (uint32_t)fs_get_index(n);
    s->__st_ino = (uint32_t)s->st_ino;
}

static void lin_fill_stat_old(lin_stat_t* s, fs_node_t* n) {
    memset(s, 0, sizeof(*s));
    s->st_nlink = 1;
    s->st_blksize = 4096;
    if (n->type == FS_DIRECTORY) {
        s->st_mode = L_S_IFDIR | 0755;
    } else {
        s->st_mode = L_S_IFREG | 0644;
        s->st_size = (int32_t)n->size;
        s->st_blocks = (n->size + 511) / 512;
    }
    s->st_ino = (uint32_t)fs_get_index(n);
}

static int32_t lin_stat_at_old(process_t* cur, int32_t dirfd, const char* upath,
                               uint32_t ubuf) {
    char path[128];
    if (fetch_user_path(path, upath, sizeof(path)) < 0) return lin_err(14);
    fs_node_t* n = lin_resolve_at(cur, dirfd, path);
    if (!n) return lin_err(2);
    lin_stat_t st;
    lin_fill_stat_old(&st, n);
    return copy_to_user((void*)ubuf, &st, sizeof(st)) ? 0 : lin_err(14);
}

static int32_t lin_fstat_old(process_t* cur, uint32_t fdno, uint32_t ubuf) {
    if (fdno >= PROC_MAX_FDS) return lin_err(9);
    proc_fd_t* fd = &cur->fd_table[fdno];
    if (!fd->in_use) return lin_err(9);
    lin_stat_t st;
    memset(&st, 0, sizeof(st));
    if (fd->is_console || fd->is_pipe) {
        st.st_mode = (fd->is_pipe ? 0010000 : L_S_IFCHR) | 0666;
        st.st_nlink = 1;
    } else {
        fs_node_t* n = fs_node_from_handle(fd->node_handle);
        if (!n) return lin_err(9);
        lin_fill_stat_old(&st, n);
    }
    return copy_to_user((void*)ubuf, &st, sizeof(st)) ? 0 : lin_err(14);
}

static int32_t lin_stat_at(process_t* cur, int32_t dirfd, const char* upath,
                           uint32_t ubuf) {
    char path[128];
    if (fetch_user_path(path, upath, sizeof(path)) < 0) return lin_err(14);
    fs_node_t* n = lin_resolve_at(cur, dirfd, path);
    if (!n) return lin_err(2);                                       // ENOENT
    lin_stat64_t st;
    lin_fill_stat64(&st, n);
    return copy_to_user((void*)ubuf, &st, sizeof(st)) ? 0 : lin_err(14);
}

static int32_t lin_fstat64(process_t* cur, uint32_t fdno, uint32_t ubuf) {
    if (fdno >= PROC_MAX_FDS) return lin_err(9);
    proc_fd_t* fd = &cur->fd_table[fdno];
    if (!fd->in_use) return lin_err(9);
    lin_stat64_t st;
    memset(&st, 0, sizeof(st));
    if (fd->is_console || fd->is_pipe) {
        st.st_mode = (fd->is_pipe ? 0010000 /*FIFO*/ : L_S_IFCHR) | 0666;
        st.st_nlink = 1;
    } else {
        fs_node_t* n = fs_node_from_handle(fd->node_handle);
        if (!n) return lin_err(9);
        lin_fill_stat64(&st, n);
    }
    return copy_to_user((void*)ubuf, &st, sizeof(st)) ? 0 : lin_err(14);
}

// statx(dirfd, path, flags, mask, buf): musl's preferred stat on modern
// kernels. i386 struct statx is 256 bytes — fill BASIC_STATS and zero the
// rest. AT_EMPTY_PATH (0x1000) + empty path means fstat(dirfd).
static int32_t lin_statx(process_t* cur, int32_t dirfd, const char* upath,
                         uint32_t flags, uint32_t ubuf) {
    lin_stat64_t st;
    memset(&st, 0, sizeof(st));
    char path[128];
    if (fetch_user_path(path, upath, sizeof(path)) < 0) return lin_err(14);
    if (!path[0] && (flags & 0x1000)) {
        if (dirfd < 0 || (uint32_t)dirfd >= PROC_MAX_FDS) return lin_err(9);
        proc_fd_t* fd = &cur->fd_table[dirfd];
        if (!fd->in_use) return lin_err(9);
        if (fd->is_console || fd->is_pipe) {
            st.st_mode = (fd->is_pipe ? 0010000 : L_S_IFCHR) | 0666;
            st.st_nlink = 1;
        } else {
            fs_node_t* n = fs_node_from_handle(fd->node_handle);
            if (!n) return lin_err(9);
            lin_fill_stat64(&st, n);
        }
    } else {
        fs_node_t* n = lin_resolve_at(cur, dirfd, path);
        if (!n) return lin_err(2);
        lin_fill_stat64(&st, n);
    }
    uint8_t sx[256];
    memset(sx, 0, sizeof(sx));
    *(uint32_t*)(sx + 0)   = 0x7ff;                       // STATX_BASIC_STATS
    *(uint32_t*)(sx + 4)   = st.st_blksize;
    *(uint32_t*)(sx + 16)  = st.st_nlink;
    *(uint16_t*)(sx + 28)  = (uint16_t)st.st_mode;
    *(uint64_t*)(sx + 32)  = st.st_ino;
    *(uint64_t*)(sx + 40)  = (uint64_t)st.st_size;
    *(uint64_t*)(sx + 48)  = st.st_blocks;
    return copy_to_user((void*)ubuf, sx, sizeof(sx)) ? 0 : lin_err(14);
}

// linux_dirent64: {u64 ino; s64 off; u16 reclen; u8 type; char name[]}
static int32_t lin_getdents(process_t* cur, uint32_t fdno, uint32_t ubuf,
                            uint32_t count, int is64) {
    if (fdno >= PROC_MAX_FDS) return lin_err(9);
    proc_fd_t* fd = &cur->fd_table[fdno];
    if (!fd->in_use || fd->is_console || fd->is_pipe) return lin_err(9);
    fs_node_t* dir = fs_node_from_handle(fd->node_handle);
    if (!dir || dir->type != FS_DIRECTORY) return lin_err(20);          // ENOTDIR
    uint32_t written = 0;
    uint32_t i = fd->offset;
    while (i < (uint32_t)dir->child_count) {
        fs_node_t* c = fs_get_node(dir->children[i]);
        i++;
        if (!c || !c->in_use) continue;
        uint32_t nl = util_strlen(c->name);
        uint32_t reclen = is64 ? (8 + 8 + 2 + 1 + nl + 1 + 7) & ~7u
                               : (4 + 4 + 2 + nl + 2 + 3) & ~3u;
        if (written + reclen > count) { i--; break; }
        uint8_t rec[96];
        memset(rec, 0, reclen > sizeof(rec) ? sizeof(rec) : reclen);
        uint8_t dt = (c->type == FS_DIRECTORY) ? 4 : 8;    // DT_DIR/DT_REG
        if (is64) {
            *(uint64_t*)rec = (uint32_t)fs_get_index(c);
            *(uint64_t*)(rec + 8) = i;                     // next index as off
            *(uint16_t*)(rec + 16) = (uint16_t)reclen;
            rec[18] = dt;
            memcpy(rec + 19, c->name, nl + 1);
        } else {
            *(uint32_t*)rec = (uint32_t)fs_get_index(c);
            *(uint32_t*)(rec + 4) = i;
            *(uint16_t*)(rec + 8) = (uint16_t)reclen;
            memcpy(rec + 10, c->name, nl + 1);
            rec[reclen - 1] = dt;
        }
        if (!copy_to_user((void*)(ubuf + written), rec, reclen)) {
            i--;                                    // don't consume the entry
            if (!written) return lin_err(14);        // pure EFAULT, not EOF
            break;
        }
        written += reclen;
    }
    fd->offset = i;
    return written;
}

// brk(addr): Linux returns the current break after the call — the new break
// on success, the old one on failure (never -1/errno).
static uint32_t lin_brk(process_t* cur, uint32_t addr) {
    if (addr < 0x40000000) return cur->heap_next_va;
    int32_t incr = (int32_t)(addr - cur->heap_next_va);
    if (incr != 0 && sysimp_sbrk(cur, incr) < 0) return cur->heap_next_va;
    return addr ? addr : cur->heap_next_va;
}

// mmap2(addr,len,prot,flags,fd,pgoff). Anonymous and file-backed
// MAP_PRIVATE supported; file contents are copied in eagerly (the fs keeps
// whole files in memory anyway). MAP_SHARED file mappings -> ENOSYS.
static int32_t lin_mmap2(process_t* cur, uint32_t addr, uint32_t len,
                         uint32_t prot, uint32_t flags, int32_t fdno,
                         uint32_t pgoff) {
    if (!len) return lin_err(22);
    uint32_t bytes = (len + 4095u) & ~4095u;
    if (bytes == 0) return lin_err(22);

    const uint8_t* src = 0;
    uint32_t src_size = 0;
    uint32_t sh_node = 0;
    if (!(flags & 0x20 /*MAP_ANONYMOUS*/)) {
        if (fdno < 0 || fdno >= PROC_MAX_FDS) return lin_err(9);
        proc_fd_t* f = &cur->fd_table[fdno];
        if (!f->in_use || f->is_console || f->is_pipe) return lin_err(9);
        fs_node_t* n = fs_node_from_handle(f->node_handle);
        if (!n || n->type != FS_FILE) return lin_err(19);              // ENODEV
        src = (const uint8_t*)n->data;
        src_size = n->size;
        // MAP_SHARED writable maps keep the node cookie — munmap/msync
        // writes the pages back into the file buffer.
        if ((flags & 0x01) && (prot & 0x2 /*PROT_WRITE*/))
            sh_node = f->node_handle;
    }

    uint32_t base;
    if (flags & 0x10 /*MAP_FIXED*/) {
        base = addr & ~4095u;
        // Never accept a fixed user mapping inside the 0-256MB physical
        // identity range. Process PDs share the kernel page tables there so
        // fork() can copy through physical addresses; writing a user PTE into
        // one of those shared tables corrupts the identity map itself.
        if (base < L_MMAP_FLOOR || base + bytes < base) return lin_err(22);
        if (base < L_SCRATCH_VA + 4096u && L_SCRATCH_VA < base + bytes)
            return lin_err(22);     // reserved transient sendfile page
    } else {
        if (cur->linux_mmap_top < L_MMAP_FLOOR ||
            bytes > cur->linux_mmap_top - L_MMAP_FLOOR) return lin_err(12);
        base = cur->linux_mmap_top - bytes;
    }

    int slot = -1;
    for (int i = 0; i < 32; i++)
        if (!cur->linux_mmaps[i][0]) { slot = i; break; }
    if (slot < 0) return lin_err(12);

    uint32_t* pd = (uint32_t*)process_get_page_directory();
    for (uint32_t va = base; va < base + bytes; va += 4096) {
        uint32_t pde = pd[va >> 22];
        if (pde & PAGE_PRESENT) {
            uint32_t* pt = (uint32_t*)(pde & 0xFFFFF000);
            uint32_t old_pte = pt[(va >> 12) & 0x3FF];
            if (old_pte & PAGE_PRESENT) {
                if (flags & 0x10) {
                    // MAP_FIXED replaces the existing mapping, not skips it.
                    pt[(va >> 12) & 0x3FF] = 0;
                    pmm_free_page((void*)(old_pte & 0xFFFFF000));
                } else {
                    // Roll back on overlap for non-FIXED.
                    for (uint32_t o = base; o < va; o += 4096) {
                        uint32_t pde2 = pd[o >> 22];
                        uint32_t* pt2 = (uint32_t*)(pde2 & 0xFFFFF000);
                        uint32_t fr = pt2[(o >> 12) & 0x3FF];
                        pt2[(o >> 12) & 0x3FF] = 0;
                        if (fr & PAGE_PRESENT) pmm_free_page((void*)(fr & 0xFFFFF000));
                    }
                    return lin_err(12);
                }
            }
        }
        uint32_t phys = (uint32_t)pmm_alloc_page();
        if (!phys) {
            for (uint32_t o = base; o < va; o += 4096) {
                uint32_t pde2 = pd[o >> 22];
                if (!(pde2 & PAGE_PRESENT)) continue;
                uint32_t* pt2 = (uint32_t*)(pde2 & 0xFFFFF000);
                uint32_t fr = pt2[(o >> 12) & 0x3FF];
                pt2[(o >> 12) & 0x3FF] = 0;
                if (fr & PAGE_PRESENT) pmm_free_page((void*)(fr & 0xFFFFF000));
            }
            return lin_err(12);
        }
        map_page_for_directory(pd, va, phys, PAGE_RW | PAGE_USER);
        memset((void*)va, 0, 4096);
    }

    if (src) {
        uint64_t foff = (uint64_t)pgoff * 4096u;
        if (foff < src_size) {
            uint32_t avail = src_size - (uint32_t)foff;
            uint32_t n = len < avail ? len : avail;
            memcpy((void*)base, src + foff, n);
        }
    }
    cur->linux_mmaps[slot][0] = base;
    cur->linux_mmaps[slot][1] = bytes;
    cur->linux_mmaps[slot][2] = sh_node;
    cur->linux_mmaps[slot][3] = sh_node ? pgoff * 4096u : 0;
    if (!(flags & 0x10)) cur->linux_mmap_top = base;
    return (int32_t)base;
}

// Flush the MAP_SHARED part of one mmap record's [mb, mb+ms) back to its
// file — shared by munmap drop and msync.
static void lin_shared_writeback(process_t* cur, int i,
                                 uint32_t addr, uint32_t end) {
    uint32_t mb = cur->linux_mmaps[i][0], ms = cur->linux_mmaps[i][1];
    uint32_t nb = cur->linux_mmaps[i][2];
    if (!nb || !mb || mb < addr || mb + ms > end) return;
    fs_node_t* n = fs_node_from_handle(nb);
    uint32_t off = cur->linux_mmaps[i][3];
    if (!n || n->type != FS_FILE || !n->data || off >= n->allocated_size)
        return;
    uint32_t wlen = ms;
    if (off + wlen > n->allocated_size) wlen = n->allocated_size - off;
    memcpy(n->data + off, (void*)mb, wlen);
    if (off + wlen > n->size) n->size = off + wlen;
    fs_mark_dirty(n);
}

static int32_t lin_munmap(process_t* cur, uint32_t addr, uint32_t len) {
    if (!len || (addr & 4095u)) return lin_err(22);       // addr must be aligned
    uint32_t bytes = (len + 4095u) & ~4095u;
    uint32_t end = addr + bytes;
    if (end < addr) return lin_err(22);                   // wraparound
    // mmap owns only the high arena. Without this bound a user munmap of an
    // identity-range VA would walk the SHARED kernel page table and free the
    // physical frame named by the identity PTE — instant PMM/page-table
    // corruption even though no user mapping was ever installed there.
    if (addr < L_MMAP_FLOOR) return lin_err(22);
    uint32_t* pd = (uint32_t*)process_get_page_directory();
    for (uint32_t va = addr; va < end; va += 4096) {
        uint32_t pde = pd[va >> 22];
        if (!(pde & PAGE_PRESENT)) continue;
        uint32_t* pt = (uint32_t*)(pde & 0xFFFFF000);
        uint32_t fr = pt[(va >> 12) & 0x3FF];
        pt[(va >> 12) & 0x3FF] = 0;
        if (fr & PAGE_PRESENT) pmm_free_page((void*)(fr & 0xFFFFF000));
    }
    __asm__ volatile("mov %%cr3, %%eax; mov %%eax, %%cr3" ::: "eax", "memory");
    for (int i = 0; i < 32; i++) {
        uint32_t mb = cur->linux_mmaps[i][0], ms = cur->linux_mmaps[i][1];
        // MAP_SHARED write-back: flush the mapped bytes into the file
        // before the record is dropped.
        lin_shared_writeback(cur, i, addr, end);
        // Drop records fully covered by the unmap; partial unmaps keep the
        // record (conservative — leaks the bookkeeping slot, not the pages).
        if (mb && mb >= addr && mb + ms <= end) {
            cur->linux_mmaps[i][0] = 0;
            cur->linux_mmaps[i][1] = 0;
            cur->linux_mmaps[i][2] = 0;
            cur->linux_mmaps[i][3] = 0;
        }
    }
    return 0;
}

// msync(addr, len, flags): flush shared-file maps overlapping the range.
static int32_t lin_msync(process_t* cur, uint32_t addr, uint32_t len) {
    uint32_t end = addr + ((len + 4095u) & ~4095u);
    for (int i = 0; i < 32; i++)
        lin_shared_writeback(cur, i, addr, end);
    return 0;
}

// mremap(old, oldlen, newlen, MREMAP_MAYMOVE, newaddr): move a live map.
// Only whole-record moves are supported — musl's realloc always passes
// the exact region it was given.
static int32_t lin_mremap(process_t* cur, uint32_t old, uint32_t oldlen,
                          uint32_t newlen, uint32_t flags, uint32_t naddr) {
    (void)naddr;
    if (!(flags & 1)) return lin_err(22);                // only MAYMOVE
    if (!newlen) return lin_err(22);
    int rec = -1;
    for (int i = 0; i < 32; i++)
        if (cur->linux_mmaps[i][0] == old) { rec = i; break; }
    if (rec < 0) return lin_err(14);
    uint32_t obytes = cur->linux_mmaps[rec][1];
    uint32_t copy = oldlen < obytes ? oldlen : obytes;
    int32_t nb = lin_mmap2(cur, 0, newlen, 3 /*RW*/,
                           0x22 /*PRIVATE|ANON*/, -1, 0);
    if (nb < 0) return nb;
    if (copy > newlen) copy = newlen;
    memcpy((void*)nb, (const void*)old, copy);
    lin_munmap(cur, old, obytes);
    return nb;
}

// i386 user_desc for set_thread_area: {entry,base,limit,flags(u32 bits)}.
// gdt_encode always uses G=1 (page granularity), so a byte-granular limit
// (limit_in_pages flag clear) is converted to pages here.
static int32_t lin_set_thread_area(process_t* cur, uint32_t udesc) {
    uint32_t d[4] = {0, 0, 0, 0};
    if (!copy_from_user(d, (const void*)udesc, sizeof(d))) {
        if (!copy_from_user(d, (const void*)udesc, 12)) return lin_err(14);
        d[3] = 0;
    }
    uint32_t limit = d[2];
    if (!(d[3] & 0x10)) limit = (limit + 4095u) >> 12;   // bytes -> pages
    cur->tls_base = d[1];
    cur->tls_limit = limit;
    cur->tls_present = 1;
    gdt_set_tls(1, d[1], limit);
    // We own a single slot — report GDT index 7 so musl loads %gs = 0x3B.
    if (d[0] == 0xFFFFFFFF)
        copy_to_user((void*)udesc, "\x07\x00\x00\x00", 4);
    return 0;
}

// Write to fd via sysimp_write (host order).
static int32_t lin_writev(process_t* cur, uint32_t fdno, uint32_t iov,
                          uint32_t cnt) {
    if (cnt > 1024) return lin_err(22);
    uint32_t total = 0;
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t v[2];
        if (!copy_from_user(v, (const void*)(iov + i * 8), 8)) return lin_err(14);
        if (!v[1]) continue;
        int32_t n = sysimp_write(cur, fdno, v[0], v[1]);
        if (n < 0) return total ? (int32_t)total : n;
        total += n;
        if ((uint32_t)n < v[1]) break;
    }
    return (int32_t)total;
}

static int32_t lin_readv(process_t* cur, uint32_t fdno, uint32_t iov,
                         uint32_t cnt) {
    if (cnt > 1024) return lin_err(22);
    uint32_t total = 0;
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t v[2];
        if (!copy_from_user(v, (const void*)(iov + i * 8), 8)) return lin_err(14);
        if (!v[1]) continue;
        int32_t n = sysimp_read(cur, fdno, v[0], v[1]);
        if (n < 0) return total ? (int32_t)total : n;
        total += n;
        if ((uint32_t)n < v[1]) break;
    }
    return (int32_t)total;
}

static int32_t lin_pread(process_t* cur, uint32_t fdno, uint32_t buf,
                         uint32_t len, uint32_t off_lo) {
    if (fdno >= PROC_MAX_FDS) return lin_err(9);
    proc_fd_t* fd = &cur->fd_table[fdno];
    if (!fd->in_use) return lin_err(9);
    uint32_t save = fd->offset;
    fd->offset = off_lo;
    int32_t r = sysimp_read(cur, fdno, buf, len);
    fd->offset = save;
    return r;
}

static int32_t lin_pwrite(process_t* cur, uint32_t fdno, uint32_t buf,
                          uint32_t len, uint32_t off_lo) {
    if (fdno >= PROC_MAX_FDS) return lin_err(9);
    proc_fd_t* fd = &cur->fd_table[fdno];
    if (!fd->in_use) return lin_err(9);
    uint32_t save = fd->offset;
    fd->offset = off_lo;
    int32_t r = sysimp_write(cur, fdno, buf, len);
    fd->offset = save;
    return r;
}

static int32_t lin_llseek(process_t* cur, uint32_t fdno, uint32_t off_hi,
                          uint32_t off_lo, uint32_t uresult, uint32_t whence) {
    if (fdno >= PROC_MAX_FDS) return lin_err(9);
    proc_fd_t* fd = &cur->fd_table[fdno];
    if (!fd->in_use || fd->is_console || fd->is_pipe) return lin_err(29); // ESPIPE
    if (off_hi) return lin_err(22);                        // >4GB unsupported
    int32_t r = sysimp_lseek(cur, fdno, (int32_t)off_lo, whence);
    if (r < 0) return r;
    uint64_t res = (uint32_t)r;
    return copy_to_user((void*)uresult, &res, 8) ? 0 : lin_err(14);
}

// epoll instances: a watched {fd,events,data} set per fd. Readiness mirrors
// lin_poll_once — level-triggered only (EPOLLET is accepted but ignored).
#define L_EPOLL_MAX 16
#define L_EPOLL_EV 48
typedef struct {
    uint8_t  used;
    uint32_t owner;
    int      nev;
    struct { uint32_t fd, events; uint64_t data; } ev[L_EPOLL_EV];
} lin_epoll_t;
static lin_epoll_t lin_epolls[L_EPOLL_MAX];

static int lin_epoll_fd_ready(proc_fd_t* f, uint32_t ev) {
    if (!f->in_use) return 0x20;                     // POLLNVAL
    if (f->is_console) {
        int rev = 0;
        if ((ev & 1) && posix_stdin_has_data()) rev |= 1;
        if (ev & 4) rev |= 4;                       // always writable
        return rev;
    }
    if (f->is_pipe) {
        int rev = 1;                                // conservatively readable
        if ((ev & 4) && f->pipe_write) rev |= 4;
        return rev;
    }
    return (int)(ev & 0x1FF);                        // files/sockets: ready
}

static int32_t lin_epoll_create(process_t* cur) {
    int slot = -1;
    for (int i = 0; i < L_EPOLL_MAX; i++)
        if (!lin_epolls[i].used) { slot = i; break; }
    if (slot < 0) return lin_err(24);                 // EMFILE
    int fdno = proc_fd_alloc(cur);
    if (fdno < 0) return lin_err(24);
    proc_fd_t* f = &cur->fd_table[fdno];
    memset(f, 0, sizeof(*f));
    f->in_use = 1;
    f->is_epoll = 1;
    f->node_handle = (uint32_t)slot;
    lin_epolls[slot].used = 1;
    lin_epolls[slot].owner = cur->pid;
    lin_epolls[slot].nev = 0;
    return fdno;
}

static int32_t lin_epoll_ctl(process_t* cur, uint32_t efd, uint32_t op,
                             uint32_t fdn, uint32_t uev) {
    if (efd >= PROC_MAX_FDS || fdn >= PROC_MAX_FDS) return lin_err(9);
    proc_fd_t* e = &cur->fd_table[efd];
    if (!e->in_use || !e->is_epoll) return lin_err(22);
    lin_epoll_t* ep = &lin_epolls[e->node_handle];
    int at = -1;
    for (int i = 0; i < ep->nev; i++)
        if (ep->ev[i].fd == fdn) { at = i; break; }
    if (op == 1) {                                    // EPOLL_CTL_ADD
        if (at >= 0) return lin_err(17);              // EEXIST
        if (ep->nev >= L_EPOLL_EV) return lin_err(12);
        struct { uint32_t events; uint64_t data; } __attribute__((packed)) u;
        if (!copy_from_user(&u, (const void*)uev, sizeof(u))) return lin_err(14);
        ep->ev[ep->nev].fd = fdn;
        ep->ev[ep->nev].events = u.events;
        ep->ev[ep->nev].data = u.data;
        ep->nev++;
        return 0;
    }
    if (at < 0) return lin_err(2);                    // ENOENT
    if (op == 2) {                                    // EPOLL_CTL_DEL
        ep->ev[at] = ep->ev[--ep->nev];
        return 0;
    }
    if (op == 3) {                                    // EPOLL_CTL_MOD
        struct { uint32_t events; uint64_t data; } __attribute__((packed)) u;
        if (!copy_from_user(&u, (const void*)uev, sizeof(u))) return lin_err(14);
        ep->ev[at].events = u.events;
        ep->ev[at].data = u.data;
        return 0;
    }
    return lin_err(22);
}

static int32_t lin_epoll_wait(process_t* cur, uint32_t efd, uint32_t uevs,
                              int32_t maxev, int32_t timeout_ms) {
    if (efd >= PROC_MAX_FDS) return lin_err(9);
    proc_fd_t* e = &cur->fd_table[efd];
    if (!e->in_use || !e->is_epoll) return lin_err(22);
    if (maxev <= 0 || maxev > L_EPOLL_EV) return lin_err(22);
    lin_epoll_t* ep = &lin_epolls[e->node_handle];
    int out = 0;
    for (int i = 0; i < ep->nev && out < maxev; i++) {
        uint32_t fdn = ep->ev[i].fd;
        if (fdn >= PROC_MAX_FDS) continue;
        int rev = lin_epoll_fd_ready(&cur->fd_table[fdn], ep->ev[i].events);
        if (!rev) continue;
        struct { uint32_t events; uint64_t data; } __attribute__((packed)) u;
        u.events = (uint32_t)rev;
        u.data = ep->ev[i].data;
        if (!copy_to_user((void*)(uevs + out * sizeof(u)), &u, sizeof(u)))
            return lin_err(14);
        out++;
    }
    (void)timeout_ms;
    return out;
}

static int32_t lin_close(process_t* cur, uint32_t fdno) {
    if (fdno >= PROC_MAX_FDS) return lin_err(9);
    proc_fd_t* fd = &cur->fd_table[fdno];
    if (!fd->in_use) return lin_err(9);
    if (fd->is_epoll && fd->node_handle < L_EPOLL_MAX)
        lin_epolls[fd->node_handle].used = 0;
    posix_fd_release(fd);
    return 0;
}

static int32_t lin_dup_to(process_t* cur, uint32_t oldfd, int32_t newfd,
                          uint32_t min_fd) {
    if (oldfd >= PROC_MAX_FDS) return lin_err(9);
    proc_fd_t* old = &cur->fd_table[oldfd];
    if (!old->in_use) return lin_err(9);
    int nfd;
    if (newfd < 0) {
        nfd = PROC_MAX_FDS;
        for (uint32_t i = min_fd; i < PROC_MAX_FDS; i++)
            if (!cur->fd_table[i].in_use) { nfd = (int)i; break; }
        if (nfd == PROC_MAX_FDS) return lin_err(24);        // EMFILE
    } else {
        nfd = newfd;
        if (nfd >= PROC_MAX_FDS) return lin_err(9);
        if ((uint32_t)nfd == oldfd) return nfd;
        if (cur->fd_table[nfd].in_use) posix_fd_release(&cur->fd_table[nfd]);
    }
    // Reuse Gemini's pipe refcount bump by mirroring the SYS_DUP2 copy.
    uint8_t was_pipe = old->is_pipe, was_pw = old->pipe_write;
    cur->fd_table[nfd] = *old;
    if (was_pipe) {
        extern void posix_pipe_dup_ref(uint32_t handle, int is_write);
        posix_pipe_dup_ref(old->node_handle, was_pw);
    }
    return nfd;
}

// Minimal poll: report readiness once; when nothing is ready and a timeout
// is requested, sleep one tick quantum and report a timeout — callers retry.
static int32_t lin_poll_once(process_t* cur, uint32_t ufds, uint32_t nfds,
                             int32_t timeout_ms) {
    if (nfds > 64) return lin_err(22);
    uint32_t ready = 0;
    for (uint32_t i = 0; i < nfds; i++) {
        struct { int32_t fd; int16_t ev, rev; } p;
        if (!copy_from_user(&p, (const void*)(ufds + i * 8), 8)) return lin_err(14);
        p.rev = 0;
        if (p.fd < 0) { copy_to_user((void*)(ufds + i * 8), &p, 8); continue; }
        if ((uint32_t)p.fd >= PROC_MAX_FDS) { p.rev = 0x20 /*POLLNVAL*/; }
        else {
            proc_fd_t* f = &cur->fd_table[p.fd];
            if (!f->in_use) p.rev = 0x20;
            else if (f->is_console) {
                if ((p.ev & 1) && posix_stdin_has_data()) p.rev |= 1;
                if (p.ev & 4) p.rev |= 4;              // console always writable
            }
            else if (f->is_pipe) {
                p.rev |= 1;   // conservatively readable; read gives EAGAIN/EOF
                if ((p.ev & 4) && f->pipe_write) p.rev |= 4;
            }
            else p.rev |= (short)(p.ev & 0x1FF);
        }
        if (p.rev) ready++;
        if (!copy_to_user((void*)(ufds + i * 8), &p, 8)) return lin_err(14);
    }
    (void)timeout_ms;
    return (int32_t)ready;
}

static int32_t lin_ioctl(process_t* cur, uint32_t fdno, uint32_t req,
                         uint32_t arg) {
    if (fdno >= PROC_MAX_FDS) return lin_err(9);
    proc_fd_t* f = &cur->fd_table[fdno];
    if (!f->in_use) return lin_err(9);
    switch (req) {
    case 0x5401: { /* TCGETS — 36-byte i386 termios */
        if (!f->is_console) return lin_err(25);            // ENOTTY
        uint8_t t[36];
        memset(t, 0, sizeof(t));
        *(uint32_t*)(t + 0)  = 0x6D02;                     // c_iflag (ICRNL|IXON)
        *(uint32_t*)(t + 4)  = 0x0005;                     // c_oflag (OPOST|ONLCR)
        *(uint32_t*)(t + 8)  = 0x00BF;                     // c_cflag (CS8|CREAD|HUPCL)
        *(uint32_t*)(t + 12) = cur->tty_lflag;             // c_lflag
        t[16] = 0;                                         // c_line
        memset(t + 17, 3, 19);                             // c_cc ~ ^C
        t[17 + 2] = 28;  t[17 + 3] = 127;                  // VQUIT, VERASE
        t[17 + 8] = 21;  t[17 + 9] = 4;                    // VSWTCH, VEOF
        return copy_to_user((void*)arg, t, sizeof(t)) ? 0 : lin_err(14);
    }
    case 0x5402: case 0x5403: {                            // TCSETS/TCSETSW
        if (!f->is_console) return lin_err(25);
        uint8_t t[36];
        if (copy_from_user(t, (const void*)arg, sizeof(t)))
            cur->tty_lflag = *(uint32_t*)(t + 12);
        return 0;
    }
    case 0x5413: { /* TIOCGWINSZ */
        if (!f->is_console) return lin_err(25);
        uint16_t wz[4] = { 24, 80, 0, 0 };
        return copy_to_user((void*)arg, wz, sizeof(wz)) ? 0 : lin_err(14);
    }
    case 0x540B: case 0x540C:                              // TCFLSH, TIOCEXCL
    case 0x5410: case 0x5411:                              // TIOCX/tty misc
        return f->is_console ? 0 : lin_err(25);
    default:
        return lin_err(25);                                // ENOTTY
    }
}

static int32_t lin_fcntl(process_t* cur, uint32_t fdno, uint32_t cmd,
                         uint32_t arg) {
    if (fdno >= PROC_MAX_FDS) return lin_err(9);
    proc_fd_t* f = &cur->fd_table[fdno];
    if (!f->in_use) return lin_err(9);
    switch (cmd) {
    case 0: return lin_dup_to(cur, fdno, -1, arg);          // F_DUPFD
    case 1: return 0;                                       // F_GETFD
    case 2: return 0;                                       // F_SETFD
    case 3:                                                 // F_GETFL
        return (int32_t)(f->accmode | (f->append ? 0x400 : 0));
    case 4: f->append = (arg & 0x400) ? 1 : 0; return 0;    // F_SETFL
    case 5: case 6: case 7: return lin_err(11);             // locks
    case 1030: return lin_dup_to(cur, fdno, -1, arg);       // F_DUPFD_CLOEXEC
    default: return lin_err(22);
    }
}

static int32_t lin_uname(uint32_t ubuf) {
    char b[6][65];
    memset(b, 0, sizeof(b));
    memcpy(b[0], "Linux", 6);
    memcpy(b[1], "gemini", 7);
    memcpy(b[2], "5.15.0-gemini", 14);
    memcpy(b[3], "#1 Gemini OS", 13);
    memcpy(b[4], "i686", 5);
    memcpy(b[5], "localdomain", 12);
    return copy_to_user((void*)ubuf, b, sizeof(b)) ? 0 : lin_err(14);
}

static int32_t lin_getcwd(process_t* cur, uint32_t ubuf, uint32_t size) {
    fs_node_t* n = cur->cwd ? cur->cwd : fs_get_appdata();
    if (!n) n = fs_get_root();
    char parts[12][FS_MAX_NAME];
    int depth = 0;
    while (n && n->parent >= 0 && depth < 12) {
        memcpy(parts[depth], n->name, FS_MAX_NAME);
        parts[depth][FS_MAX_NAME - 1] = 0;
        depth++;
        n = fs_get_node(n->parent);
    }
    char out[256];
    uint32_t pos = 0;
    if (depth == 0) out[pos++] = '/';
    else for (int i = depth - 1; i >= 0 && pos < sizeof(out) - FS_MAX_NAME - 1; i--) {
        out[pos++] = '/';
        for (int j = 0; parts[i][j]; j++) out[pos++] = parts[i][j];
    }
    out[pos] = 0;
    if (pos + 1 > size) return lin_err(34);                 // ERANGE
    return copy_to_user((void*)ubuf, out, pos + 1) ? (int32_t)(pos + 1)
                                                 : lin_err(14);
}

static int32_t lin_unlink_path(process_t* cur, int32_t dirfd, const char* upath,
                               int is_dir) {
    char path[128];
    if (fetch_user_path(path, upath, sizeof(path)) < 0) return lin_err(14);
    fs_node_t* n = lin_resolve_at(cur, dirfd, path);
    if (!n) return lin_err(2);
    fs_node_t* appdata = fs_get_appdata();
    if (!appdata || n == appdata || !fs_node_under(n, appdata)) return lin_err(1);
    if (is_dir) {
        if (n->type != FS_DIRECTORY) return lin_err(20);
        if (n->child_count > 0) return lin_err(39);
    } else {
        if (n->type != FS_FILE) return lin_err(21);
    }
    int r = fs_delete_permanent(n);
    fs_sync();
    return r == 0 ? 0 : lin_err(1);
}

static int32_t lin_mkdir_at(process_t* cur, int32_t dirfd, const char* upath) {
    char path[128];
    if (fetch_user_path(path, upath, sizeof(path)) < 0) return lin_err(14);
    if (lin_resolve_at(cur, dirfd, path)) return lin_err(17);
    char leaf[FS_MAX_NAME];
    fs_node_t* parent = lin_parent_at(cur, dirfd, path, leaf, sizeof(leaf));
    fs_node_t* appdata = fs_get_appdata();
    if (!parent || !appdata || !fs_node_under(parent, appdata)) return lin_err(1);
    return fs_create_dir(parent, leaf) ? 0 : lin_err(1);
}

static int32_t lin_rename_at(process_t* cur, int32_t oldfd, const char* uold,
                             int32_t newfd, const char* unew) {
    char oldp[128], newp[128];
    if (fetch_user_path(oldp, uold, sizeof(oldp)) < 0 ||
        fetch_user_path(newp, unew, sizeof(newp)) < 0) return lin_err(14);
    fs_node_t* src = lin_resolve_at(cur, oldfd, oldp);
    fs_node_t* appdata = fs_get_appdata();
    if (!src) return lin_err(2);
    if (!appdata || src == appdata || !fs_node_under(src, appdata)) return lin_err(1);
    char leaf[FS_MAX_NAME];
    fs_node_t* dparent = lin_parent_at(cur, newfd, newp, leaf, sizeof(leaf));
    if (!dparent || !fs_node_under(dparent, appdata)) return lin_err(1);
    fs_node_t* dst = fs_find_child(dparent, leaf);
    if (dst == src) return 0;
    if (dst) {
        if (src->type == FS_DIRECTORY && dst->type != FS_DIRECTORY) return lin_err(20);
        if (src->type != FS_DIRECTORY && dst->type == FS_DIRECTORY) return lin_err(21);
        if (dst->type == FS_DIRECTORY && dst->child_count > 0) return lin_err(39);
        if (fs_delete_permanent(dst) != 0) return lin_err(1);
    }
    fs_node_t* old_parent = fs_get_node(src->parent);
    if (fs_move(src, dparent, leaf) != 0) return lin_err(1);
    fs_mark_dirty(src);
    if (old_parent) fs_mark_dirty(old_parent);
    fs_sync();
    return 0;
}

static int32_t lin_sendfile_impl(process_t* cur, uint32_t out_fd, uint32_t in_fd,
                                 uint32_t uoff, uint32_t count, int off64) {
    if (in_fd >= PROC_MAX_FDS || out_fd >= PROC_MAX_FDS) return lin_err(9);
    proc_fd_t* fi = &cur->fd_table[in_fd];
    if (!fi->in_use || fi->is_console || fi->is_pipe) return lin_err(22);
    // sysimp_read/write require PAGE_USER buffers — pump through a scratch
    // user page then unmap it. The VA must stay outside the physical
    // identity map, the top-down mmap arena, and the heap. In particular
    // L_MMAP_FLOOR-4096 (0x0FFFF000) is inside the shared identity PTs:
    // using it overwrites the identity PTE for physical page 0x0FFFF000, and
    // fork() later faults when pmm hands that page out as a copy destination.
    uint32_t scratch = L_SCRATCH_VA;
    uint32_t* pd = (uint32_t*)process_get_page_directory();
    uint32_t phys = (uint32_t)pmm_alloc_page();
    if (!phys) return lin_err(12);
    map_page_for_directory(pd, scratch, phys, PAGE_RW | PAGE_USER);
    uint32_t total = 0;
    uint32_t save = fi->offset;
    if (uoff) {
        uint32_t o;
        if (!copy_from_user(&o, (const void*)uoff, 4)) {
            uint32_t pde0 = pd[scratch >> 22];
            uint32_t* pt0 = (uint32_t*)(pde0 & 0xFFFFF000);
            pt0[(scratch >> 12) & 0x3FF] = 0;
            pmm_free_page((void*)phys);
            return lin_err(14);
        }
        fi->offset = o;               // high dword ignored: files are <4GB
    }
    while (total < count) {
        uint32_t chunk = count - total;
        if (chunk > 4096) chunk = 4096;
        int32_t r = sysimp_read(cur, in_fd, scratch, chunk);
        if (r <= 0) break;
        int32_t w = sysimp_write(cur, out_fd, scratch, r);
        if (w <= 0) break;
        total += w;
        if (w < r) break;
    }
    if (uoff) {
        copy_to_user((void*)uoff, &fi->offset, 4);
        if (off64) {                       // loff_t*: keep the high dword 0
            uint32_t z = 0;
            copy_to_user((void*)(uoff + 4), &z, 4);
        }
        fi->offset = save;
    }
    uint32_t pde = pd[scratch >> 22];
    uint32_t* pt = (uint32_t*)(pde & 0xFFFFF000);
    pt[(scratch >> 12) & 0x3FF] = 0;
    pmm_free_page((void*)phys);
    __asm__ volatile("invlpg (%0)" :: "r"(scratch) : "memory");
    return (int32_t)total;
}

static int32_t lin_sendfile(process_t* cur, uint32_t out, uint32_t in,
                            uint32_t uoff, uint32_t count) {
    return lin_sendfile_impl(cur, out, in, uoff, count, 0);
}
static int32_t lin_sendfile64(process_t* cur, uint32_t out, uint32_t in,
                              uint32_t uoff, uint32_t count) {
    return lin_sendfile_impl(cur, out, in, uoff, count, 1);
}

// Sentinel returned by lin_wait when a blocking wait must sleep: the
// dispatcher marks the process BLOCKED and rewinds eip onto `int 0x80` so
// the syscall re-runs on wakeup. Can't be a real errno or pid.
#define LIN_BLOCK  (-0x70000000)

static int32_t lin_wait(process_t* cur, int32_t pid, uint32_t ustatus,
                        int32_t options) {
    if (pid == -1) {
        // waitpid(-1): reap any child of this process.
        int32_t code = 0; uint32_t cpid = 0;
        int r = process_wait_status_any(cur->pid, &code, &cpid);
        if (r == -2) return lin_err(10);              // ECHILD
        if (r == -1)
            return (options & 1) ? 0 : LIN_BLOCK;     // WNOHANG or sleep
        if (ustatus) {
            int32_t st = (code & 0x40000000) ? (code & 0x7F)
                         : ((code & 0xFF) << 8);       // signal vs WIFEXITED
            if (!copy_to_user((void*)ustatus, &st, 4)) return lin_err(14);
        }
        return (int32_t)cpid;
    }
    if (pid <= 0) return lin_err(10);                   // ECHILD (no groups)
    int32_t code = 0;
    int r = process_wait_status((uint32_t)pid, &code);
    if (r == -2) return lin_err(10);
    if (r == -1)
        return (options & 1) ? 0 : LIN_BLOCK;           // WNOHANG or sleep
    if (ustatus) {
        int32_t st = (code & 0x40000000) ? (code & 0x7F)
                     : ((code & 0xFF) << 8);            // signal vs WIFEXITED
        if (!copy_to_user((void*)ustatus, &st, 4)) return lin_err(14);
    }
    return pid;
}

// waitid(idtype, id, siginfo*, options, rusage*): idtype P_ALL=0, P_PID=1,
// P_PGID=2 (unsupported — no process groups). siginfo fields at i386
// offsets: si_signo+0 si_errno+4 si_code+8 si_pid+12 si_uid+16 si_status+20.
static int32_t lin_waitid(process_t* cur, int32_t idtype, int32_t id,
                          uint32_t uinfo, int32_t options) {
    int32_t pid;
    if (idtype == 0) pid = -1;                          // P_ALL
    else if (idtype == 1) pid = id;                     // P_PID
    else return lin_err(10);                            // P_PGID -> ECHILD
    int32_t code = 0; uint32_t cpid = 0;
    int r = (pid == -1)
        ? process_wait_status_any(cur->pid, &code, &cpid)
        : (cpid = (uint32_t)pid, process_wait_status((uint32_t)pid, &code));
    if (r == -2) return lin_err(10);                    // ECHILD
    if (r == -1)
        return (options & 1) ? 0 : LIN_BLOCK;           // WNOHANG or sleep
    if (uinfo) {
        uint8_t si[128]; memset(si, 0, sizeof(si));
        *(uint32_t*)(si + 0)  = 17;                     // si_signo = SIGCHLD
        *(uint32_t*)(si + 8)  = 1;                      // si_code = CLD_EXITED
        *(uint32_t*)(si + 12) = cpid;                   // si_pid
        *(uint32_t*)(si + 20) = code;                   // si_status
        if (!copy_to_user((void*)uinfo, si, sizeof(si))) return lin_err(14);
    }
    return 0;
}

// execve(path, argv, envp): resolve the file, copy argv strings out of the
// doomed address space, then rebuild the image in place. envp is ignored
// (the compat layer exports a fixed environment).
static int32_t lin_execve(process_t* cur, registers_t* regs,
                          uint32_t upath, uint32_t uargv) {
    char path[256];
    if (fetch_user_path(path, (const char*)upath, sizeof(path)) < 0)
        return lin_err(14);
    fs_node_t* n = lin_resolve_at(cur, L_AT_FDCWD, path);
    if (!n || n->type != FS_FILE) return lin_err(2);
    static char argstr[24][128];
    const char* argv_v[25];
    int ac = 0;
    if (uargv) {
        for (; ac < 24; ac++) {
            uint32_t p;
            if (!copy_from_user(&p, (const void*)(uargv + ac * 4), 4)) break;
            if (!p) break;
            if (fetch_user_path(argstr[ac], (const char*)p,
                                sizeof(argstr[0])) < 0) break;
            argv_v[ac] = argstr[ac];
        }
    }
    if (!ac) { argstr[0][0] = 0; argv_v[0] = argstr[0]; ac = 1; }
    argv_v[ac] = 0;
    return elf_execve(cur, n, argv_v, regs);
}

// socketcall(102): ebx=call id, ecx=user u32 arg array. Load args into regs
// and rewrite eax to the Gemini socket syscall number where one exists.
static uint32_t lin_socketcall(registers_t* regs) {
    uint32_t a[6] = {0};
    if (!copy_from_user(a, (const void*)regs->ecx, sizeof(a))) {
        regs->eax = (uint32_t)-14;
        return signal_on_return(regs);
    }
    uint32_t call = regs->ebx;
    int32_t r = -38;                                        // ENOSYS default
    switch (call) {
    case 1:  regs->ebx = a[0]; regs->ecx = a[1]; regs->eax = SYS_SOCK_SOCKET; return 0;
    case 2:  regs->ebx = a[0]; regs->ecx = a[1]; regs->eax = SYS_SOCK_BIND; return 0;
    case 3:  regs->ebx = a[0]; regs->ecx = a[1]; regs->eax = SYS_SOCK_CONNECT; return 0;
    case 4:  regs->ebx = a[0]; regs->ecx = a[1]; regs->eax = SYS_SOCK_LISTEN; return 0;
    case 5:  regs->ebx = a[0]; regs->ecx = a[1]; regs->eax = SYS_SOCK_ACCEPT; return 0;
    case 6:  regs->ebx = a[0]; regs->ecx = 0; regs->edx = a[1]; regs->eax = SYS_SOCK_GETNAME; return 0;
    case 7:  regs->ebx = a[0]; regs->ecx = 1; regs->edx = a[1]; regs->eax = SYS_SOCK_GETNAME; return 0;
    case 9:  regs->ebx = a[0]; regs->ecx = a[1]; regs->edx = a[2]; regs->eax = SYS_SOCK_SEND; return 0;
    case 10: regs->ebx = a[0]; regs->ecx = a[1]; regs->edx = a[2]; regs->eax = SYS_SOCK_RECV; return 0;
    case 11: regs->ebx = a[0]; regs->ecx = a[1]; regs->edx = a[2]; regs->esi = a[4]; regs->eax = SYS_SOCK_SENDTO; return 0;
    case 12: regs->ebx = a[0]; regs->ecx = a[1]; regs->edx = a[2]; regs->esi = a[4]; regs->eax = SYS_SOCK_RECVFROM; return 0;
    case 13: regs->ebx = a[0]; regs->ecx = a[1]; regs->eax = SYS_SOCK_SHUTDOWN; return 0;
    case 14: r = 0; break;                                  // setsockopt — benign no-op
    case 15: r = lin_err(95); break;                        // getsockopt
    default: break;
    }
    regs->eax = (uint32_t)r;
    return signal_on_return(regs);
}

// ---------------------------------------------------------------------------

uint32_t linux_dispatch(registers_t* regs) {
    process_t* cur = process_get_current();
    if (!cur) { regs->eax = (uint32_t)-3; return signal_on_return(regs); }
    uint32_t n = regs->eax;
    uint32_t a1 = regs->ebx, a2 = regs->ecx, a3 = regs->edx;
    uint32_t a4 = regs->esi, a5 = regs->edi, a6 = regs->ebp;
    int32_t r;

    switch (n) {
    // -- process lifecycle --------------------------------------------------
    case L_exit:
    case L_exit_group:
        cur->exit_code = (int32_t)(a1 & 0xFF);
        if (cur->console_win) {
            static const char msg[] = "\n[process exited]\n";
            console_window_write(cur->console_win, msg, sizeof(msg) - 1);
        }
        process_kill_current();
        return process_switch(regs);

    case L_fork:
    case L_vfork:
        // vfork maps to fork: the copied address space is *more* isolated
        // than vfork semantics require — always correct, just slower.
        r = (int32_t)process_fork(regs);
        break;
    case L_clone:
        // CLONE_VM = a real shared-memory thread: copy the caller's frame
        // onto child_stack and resume after int 0x80 with eax=0 — musl's
        // __clone wrapper takes it from there. TLS/SETTID/CLEARTID flags
        // are handled inside process_clone_thread.
        if (a1 & 0x00000100u) {
            r = (int32_t)process_clone_thread(regs, a1, a2, a3, a4, a5);
            break;
        }
        // THREAD/SIGHAND without VM is nonsensical — refuse it; a plain
        // clone() is just a fork with extra flags.
        if (a1 & (0x00010000u | 0x00000800u)) {
            r = lin_err(38); break;
        }
        r = (int32_t)process_fork(regs);
        break;
    case L_execve:
        r = lin_execve(cur, regs, a1, a2);
        if (r == 0) return signal_on_return(regs);   // resume in new image
        break;

    case L_getpid: case L_gettid:  r = (int32_t)cur->pid; break;
    case L_getppid: r = cur->parent_pid ? (int32_t)cur->parent_pid : 1; break;
    case L_getpgrp: case L_getpgid: case L_getsid: r = (int32_t)cur->pid; break;
    case L_setpgid: case L_setsid: r = 0; break;
    case L_getuid: case L_geteuid: case L_getgid: case L_getegid:
    case L_getuid32: case L_geteuid32: case L_getgid32: case L_getegid32:
        r = 0; break;
    case L_getresuid32: case L_getresgid32: {
        uint32_t z[3] = {0, 0, 0};
        r = copy_to_user((void*)a1, z, 12) ? 0 : lin_err(14); break;
    }
    case L_getgroups: case L_getgroups32: r = 0; break;
    case L_setgid: case L_setrlimit: case L_nice: case L_setpriority:
    case L_setitimer: case L_set_robust_list: case L_personality:
    case L_flock: case L_utime: case L_utimes: case L_utimensat:
    case L_futimesat: case L_chmod: case L_fchmod: case L_fchmodat:
    case L_chown: case L_lchown: case L_fchown: case L_chown32:
    case L_fchownat: case L_mprotect: case L_setresgid:
    case L_sigaltstack: case L_prctl:
    case 23 /*setuid*/:
    case 70 /*setreuid*/: case 71 /*setregid*/: case 74 /*sethostname*/:
    case 81 /*setgroups*/: case 111 /*vhangup*/: case 124 /*adjtimex*/:
    case 154 /*sched_setparam*/: case 155 /*sched_getparam*/:
    case 156 /*sched_setscheduler*/: case 159 /*sched_get_priority_max*/:
    case 160 /*sched_get_priority_min*/: case 184 /*capget*/:
    case 185 /*capset*/: case 203 /*setreuid32*/: case 204 /*setregid32*/:
    case 206 /*setgroups32*/: case 208 /*setresuid32*/:
    case 210 /*setresgid32*/: case 213 /*setuid32*/: case 214 /*setgid32*/:
    case 215 /*setfsuid32*/: case 216 /*setfsgid32*/:
        r = 0; break;                                       // benign no-ops
    case 157 /*sched_getscheduler*/: r = 0; break;
    case L_alarm:
        regs->eax = SYS_ALARM;                              // same arg: seconds
        return 0;
    case L_getpriority: r = 0; break;
    case L_set_tid_address: r = (int32_t)cur->pid; break;

    case L_umask: r = (int32_t)cur->linux_umask; cur->linux_umask = a1 & 0777; break;

    // -- stdio / fds ---------------------------------------------------------
    case L_read:   r = sysimp_read(cur, a1, a2, a3); break;
    case L_write:  r = sysimp_write(cur, a1, a2, a3); break;
    case L_readv:  r = lin_readv(cur, a1, a2, a3); break;
    case L_writev: r = lin_writev(cur, a1, a2, a3); break;
    case L_close:  r = lin_close(cur, a1); break;
    case L_lseek:  r = sysimp_lseek(cur, a1, (int32_t)a2, a3); break;
    case L_llseek: r = lin_llseek(cur, a1, a2, a3, a4, a5); break;
    case L_pread64:  r = lin_pread(cur, a1, a2, a3, a4); break;
    case L_pwrite64: r = lin_pwrite(cur, a1, a2, a3, a4); break;
    case L_dup:    r = lin_dup_to(cur, a1, -1, 0); break;
    case L_dup3:   r = (a3 & ~0x80000u) ? lin_err(22) : lin_dup_to(cur, a1, (int32_t)a2, 0); break;
    case L_ioctl:  r = lin_ioctl(cur, a1, a2, a3); break;
    case L_fcntl: case L_fcntl64: r = lin_fcntl(cur, a1, a2, a3); break;
    case L_pipe: case L_pipe2: {
        // fds first — on pipe alloc failure we just unmark the fd slots.
        int fr = proc_fd_alloc(cur);
        if (fr < 0) { r = lin_err(24); break; }
        cur->fd_table[fr].in_use = 1;
        int fw = proc_fd_alloc(cur);
        if (fw < 0) { cur->fd_table[fr].in_use = 0; r = lin_err(24); break; }
        extern int posix_pipe_alloc(void);
        int pi = posix_pipe_alloc();
        if (pi < 0) {
            cur->fd_table[fr].in_use = 0;
            cur->fd_table[fw].in_use = 0;
            r = lin_err(24); break;
        }
        extern void posix_pipe_setup(proc_fd_t*, int, int);
        posix_pipe_setup(&cur->fd_table[fr], pi, 0);
        posix_pipe_setup(&cur->fd_table[fw], pi, 1);
        uint32_t out[2] = { (uint32_t)fr, (uint32_t)fw };
        r = copy_to_user((void*)a1, out, 8) ? 0 : lin_err(14);
        if (r < 0) { posix_fd_release(&cur->fd_table[fr]); posix_fd_release(&cur->fd_table[fw]); }
        break;
    }
    case L_dup2:
        regs->eax = SYS_DUP2;                               // same arg layout
        return 0;

    // -- filesystem ----------------------------------------------------------
    case L_open: {
        char path[128];
        if (fetch_user_path(path, (const char*)a1, sizeof(path)) < 0) { r = lin_err(14); break; }
        r = sysimp_open(cur, path, a2 & ~0x82800u);           // drop CLOEXEC/LARGEFILE-ish
        break;
    }
    case L_openat: {
        char path[128];
        if (fetch_user_path(path, (const char*)a2, sizeof(path)) < 0) { r = lin_err(14); break; }
        r = lin_openat(cur, (int32_t)a1, path, a3 & ~0x82800u);
        break;
    }
    case L_creat: {
        char path[128];
        if (fetch_user_path(path, (const char*)a1, sizeof(path)) < 0) { r = lin_err(14); break; }
        r = sysimp_open(cur, path, 0x241);                    // WRONLY|CREAT|TRUNC
        break;
    }
    case L_access: case L_faccessat: {
        const char* up = (n == L_faccessat) ? (const char*)a2 : (const char*)a1;
        int32_t dfd = (n == L_faccessat) ? (int32_t)a1 : L_AT_FDCWD;
        char path[128];
        if (fetch_user_path(path, up, sizeof(path)) < 0) { r = lin_err(14); break; }
        r = lin_resolve_at(cur, dfd, path) ? 0 : lin_err(2);
        break;
    }
    case L_stat: case L_lstat:
        r = lin_stat_at_old(cur, L_AT_FDCWD, (const char*)a1, a2); break;
    case L_fstat:
        r = lin_fstat_old(cur, a1, a2); break;
    case L_stat64: case L_lstat64:
        r = lin_stat_at(cur, L_AT_FDCWD, (const char*)a1, a2); break;
    case L_fstat64:
        r = lin_fstat64(cur, a1, a2); break;
    case L_fstatat64:
        r = lin_stat_at(cur, (int32_t)a1, (const char*)a2, a3); break;
    case L_getdents:   r = lin_getdents(cur, a1, a2, a3, 0); break;
    case L_getdents64: r = lin_getdents(cur, a1, a2, a3, 1); break;
    case L_getcwd:     r = lin_getcwd(cur, a1, a2); break;
    case L_chdir: {
        char path[128];
        if (fetch_user_path(path, (const char*)a1, sizeof(path)) < 0) { r = lin_err(14); break; }
        fs_node_t* d = lin_resolve_at(cur, L_AT_FDCWD, path);
        if (!d || d->type != FS_DIRECTORY) { r = lin_err(2); break; }
        cur->cwd = d; r = 0; break;
    }
    case L_fchdir: {
        if (a1 >= PROC_MAX_FDS) { r = lin_err(9); break; }
        proc_fd_t* f = &cur->fd_table[a1];
        fs_node_t* d = f->in_use ? fs_node_from_handle(f->node_handle) : 0;
        if (!d || d->type != FS_DIRECTORY) { r = lin_err(20); break; }
        cur->cwd = d; r = 0; break;
    }
    case L_mkdir: case L_mkdirat:
        r = lin_mkdir_at(cur, (n == L_mkdir) ? L_AT_FDCWD : (int32_t)a1,
                         (const char*)((n == L_mkdir) ? a1 : a2)); break;
    case L_unlink:  r = lin_unlink_path(cur, L_AT_FDCWD, (const char*)a1, 0); break;
    case L_rmdir:   r = lin_unlink_path(cur, L_AT_FDCWD, (const char*)a1, 1); break;
    case L_unlinkat:
        r = lin_unlink_path(cur, (int32_t)a1, (const char*)a2, !!(a3 & 0x200)); break;
    case L_rename:
        r = lin_rename_at(cur, L_AT_FDCWD, (const char*)a1, L_AT_FDCWD, (const char*)a2); break;
    case L_renameat:
        r = lin_rename_at(cur, (int32_t)a1, (const char*)a2, (int32_t)a3, (const char*)a4); break;
    case L_link: case L_linkat: case L_symlink: case L_symlinkat:
        r = lin_err(1); break;                              // no links in GEMFS
    case L_readlink: case L_readlinkat:
        r = lin_err(22); break;                             // EINVAL: not a link
    case L_mknod: case L_mknodat:
        r = lin_err(1); break;
    case L_truncate: case L_truncate64: {
        char path[128];
        if (fetch_user_path(path, (const char*)a1, sizeof(path)) < 0) { r = lin_err(14); break; }
        fs_node_t* fn = lin_resolve_at(cur, L_AT_FDCWD, path);
        if (!fn) { r = lin_err(2); break; }
        if (fn->type != FS_FILE) { r = lin_err(21); break; }
        fs_node_t* appdata = fs_get_appdata();
        if (!appdata || !fs_node_under(fn, appdata)) { r = lin_err(1); break; }
        if (a2 > fn->allocated_size) { r = lin_err(27); break; }
        if (a2 > fn->size && fn->data) memset(fn->data + fn->size, 0, a2 - fn->size);
        fn->size = a2; fs_mark_dirty(fn); r = 0; break;
    }
    case L_ftruncate: case L_ftruncate64: {
        if (a1 >= PROC_MAX_FDS) { r = lin_err(9); break; }
        proc_fd_t* f = &cur->fd_table[a1];
        fs_node_t* fn = f->in_use ? fs_node_from_handle(f->node_handle) : 0;
        if (!fn || fn->type != FS_FILE) { r = lin_err(22); break; }
        fs_node_t* appdata = fs_get_appdata();
        if (!appdata || !fs_node_under(fn, appdata)) { r = lin_err(1); break; }
        if (a2 > fn->allocated_size) { r = lin_err(27); break; }
        if (a2 > fn->size && fn->data) memset(fn->data + fn->size, 0, a2 - fn->size);
        fn->size = a2; fs_mark_dirty(fn); r = 0; break;
    }
    case L_sync: case L_fsync: case L_fdatasync: fs_sync(); r = 0; break;
    case L_sendfile: r = lin_sendfile(cur, a1, a2, a3, a4); break;
    case L_sendfile64: r = lin_sendfile64(cur, a1, a2, a3, a4); break;

    // -- memory ---------------------------------------------------------------
    case L_brk:    regs->eax = lin_brk(cur, a1); return signal_on_return(regs);
    case L_mmap2:  r = lin_mmap2(cur, a1, a2, a3, a4, (int32_t)a5, a6); break;
    case L_munmap: r = lin_munmap(cur, a1, a2); break;
    case L_mremap: r = lin_mremap(cur, a1, a2, a3, a4, a5); break;
    case 144 /*msync*/: r = lin_msync(cur, a1, a2); break;

    // -- time -----------------------------------------------------------------
    case L_time: {
        rtc_time_t t; rtc_now(&t);
        if (a1 && !copy_to_user((void*)a1, &t.epoch, 4)) { r = lin_err(14); break; }
        r = (int32_t)t.epoch; break;
    }
    case L_gettimeofday: {
        rtc_time_t t; rtc_now(&t);
        uint32_t tv[2] = { t.epoch, (timer_ticks % LIN_TICK_HZ) * LIN_TICK_USEC };
        r = copy_to_user((void*)a1, tv, sizeof(tv)) ? 0 : lin_err(14); break;
    }
    case L_settimeofday: r = lin_err(1); break;
    case L_clock_gettime: {
        uint32_t ts[2];
        if (a1 == 1 /*CLOCK_MONOTONIC*/) {
            ts[0] = timer_ticks / LIN_TICK_HZ;
            ts[1] = (timer_ticks % LIN_TICK_HZ) * LIN_TICK_NSEC;
        } else {
            rtc_time_t t; rtc_now(&t);
            ts[0] = t.epoch;
            ts[1] = (timer_ticks % LIN_TICK_HZ) * LIN_TICK_NSEC;
        }
        r = copy_to_user((void*)a2, ts, sizeof(ts)) ? 0 : lin_err(14); break;
    }
    case 403 /*clock_gettime64*/: {
        uint32_t ts64[4];
        if (a1 == 1 /*CLOCK_MONOTONIC*/) {
            ts64[0] = timer_ticks / LIN_TICK_HZ; ts64[1] = 0;
            ts64[2] = (timer_ticks % LIN_TICK_HZ) * LIN_TICK_NSEC; ts64[3] = 0;
        } else {
            rtc_time_t t; rtc_now(&t);
            ts64[0] = t.epoch; ts64[1] = 0;
            ts64[2] = (timer_ticks % LIN_TICK_HZ) * LIN_TICK_NSEC; ts64[3] = 0;
        }
        r = copy_to_user((void*)a2, ts64, sizeof(ts64)) ? 0 : lin_err(14); break;
    }
    case L_clock_getres: {
        uint32_t ts[2] = { 0, LIN_TICK_NSEC };
        r = a2 ? (copy_to_user((void*)a2, ts, 8) ? 0 : lin_err(14)) : 0; break;
    }
    case L_times: {
        uint32_t tms[4] = { 0, 0, 0, 0 };
        if (a1 && !copy_to_user((void*)a1, tms, sizeof(tms))) { r = lin_err(14); break; }
        r = (int32_t)(timer_ticks * 100u / LIN_TICK_HZ);    // CLK_TCK=100 units
        break;
    }
    case L_nanosleep: case 267 /*clock_nanosleep (rel)*/: {
        uint32_t ts[2];
        if (!copy_from_user(ts, (const void*)a1, 8)) { r = lin_err(14); break; }
        uint32_t ms = ts[0] * 1000u + ts[1] / 1000000u;
        uint32_t ticks = (ms * LIN_TICK_HZ + 999) / 1000;
        if (!ticks) ticks = 1;
        regs->eax = 0;
        process_sleep(ticks);
        return signal_on_return((registers_t*)process_switch(regs));
    }
    case 158 /*sched_yield*/:
        regs->eax = 0;
        process_yield();
        return signal_on_return((registers_t*)process_switch(regs));
    case L_pause:
        regs->eax = (uint32_t)-4;                           // EINTR
        process_yield();
        return signal_on_return((registers_t*)process_switch(regs));

    // -- system info ------------------------------------------------------------
    case L_uname: r = lin_uname(a1); break;
    case L_sysinfo: {
        uint8_t si[112]; memset(si, 0, sizeof(si));
        *(uint32_t*)(si + 0)  = timer_ticks / LIN_TICK_HZ;   // uptime
        *(uint32_t*)(si + 16) = 128 * 1024 * 1024;           // totalram
        *(uint32_t*)(si + 20) = 64 * 1024 * 1024;            // freeram
        *(uint32_t*)(si + 60) = 4096;                        // mem_unit
        r = copy_to_user((void*)a1, si, sizeof(si)) ? 0 : lin_err(14); break;
    }
    case L_statfs: case L_statfs64: case L_fstatfs64: {
        // args: statfs(path,buf) / statfs64(path,size,buf) / fstatfs64(fd,size,buf)
        uint32_t ub = (n == L_statfs) ? a2 : a3;
        uint8_t sf[120]; memset(sf, 0, sizeof(sf));
        *(uint32_t*)(sf + 0)  = 0x4D454D47;                  // 'GEMM' type
        *(uint32_t*)(sf + 4)  = 4096;                        // bsize
        *(uint64_t*)(sf + 8)  = 8192;                        // blocks (32MB)
        *(uint64_t*)(sf + 16) = 4096;                        // bfree
        *(uint64_t*)(sf + 24) = 4096;                        // bavail
        *(uint64_t*)(sf + 32) = 256;                         // files
        *(uint64_t*)(sf + 40) = 128;                         // ffree
        *(uint32_t*)(sf + 64) = FS_MAX_NAME;                 // namelen
        *(uint32_t*)(sf + 68) = 4096;                        // frsize
        r = copy_to_user((void*)ub, sf, sizeof(sf)) ? 0 : lin_err(14); break;
    }
    case L_getrlimit: case L_ugetrlimit: {
        // rlimit {u32 cur, u32 max}
        uint32_t rl[2] = { 0xFFFFFFFFu, 0xFFFFFFFFu };
        if (a1 == 3) { rl[0] = rl[1] = 8 * 1024 * 1024; }    // RLIMIT_STACK
        else if (a1 == 7) { rl[0] = rl[1] = PROC_MAX_FDS; }  // NOFILE
        r = copy_to_user((void*)a2, rl, 8) ? 0 : lin_err(14); break;
    }
    case L_prlimit64: {
        // (pid, res, new*, old*) — report old only
        uint64_t rl = 0xFFFFFFFFFFFFFFFFull;
        if (a2 == 3) rl = 8ull * 1024 * 1024;
        else if (a2 == 7) rl = PROC_MAX_FDS;
        r = (a4 && !copy_to_user((void*)a4, &rl, 8)) ? lin_err(14) : 0; break;
    }
    case L_getrusage: {
        uint8_t ru[72]; memset(ru, 0, sizeof(ru));
        *(uint32_t*)(ru + 0) = timer_ticks / LIN_TICK_HZ;
        r = copy_to_user((void*)a1, ru, sizeof(ru)) ? 0 : lin_err(14); break;
    }
    case L_getitimer: {
        uint32_t iv[4] = {0, 0, 0, 0};
        r = copy_to_user((void*)a1, iv, 16) ? 0 : lin_err(14); break;
    }
    case L_sched_getaffinity: {
        uint32_t m = 1;
        r = (a1 < 4 || !copy_to_user((void*)a2, &m, 4)) ? lin_err(14) : 0; break;
    }

    // -- signals ------------------------------------------------------------------
    case L_rt_sigaction: {
        // (sig, k_sigaction*, old*, setsize) — k_sigaction.handler is first
        if (a1 >= 32) { r = lin_err(22); break; }
        if (a3 && !copy_to_user((void*)a3, &cur->sig_handlers[a1], 4)) { r = lin_err(14); break; }
        if (a2) {
            uint32_t h;
            if (!copy_from_user(&h, (const void*)a2, 4)) { r = lin_err(14); break; }
            cur->sig_handlers[a1] = h;
        }
        r = 0; break;
    }
    case L_rt_sigprocmask: case L_sigprocmask: {
        uint32_t sz = (n == L_rt_sigprocmask) ? a4 : 4;
        (void)sz;
        if (a3 && !copy_to_user((void*)a3, &cur->sig_mask, 4)) { r = lin_err(14); break; }
        if (a2) {
            uint32_t m;
            if (!copy_from_user(&m, (const void*)a2, 4)) { r = lin_err(14); break; }
            switch (a1) {
            case 0: cur->sig_mask |= m; break;               // SIG_BLOCK
            case 1: cur->sig_mask &= ~m; break;              // SIG_UNBLOCK
            case 2: cur->sig_mask = m; break;                // SIG_SETMASK
            default: r = lin_err(22); break;
            }
        }
        r = 0; break;
    }
    case L_rt_sigpending:
        r = copy_to_user((void*)a1, &cur->sig_pending, 4) ? 0 : lin_err(14); break;
    case L_rt_sigsuspend:
        regs->eax = (uint32_t)-4;
        process_yield();
        return signal_on_return((registers_t*)process_switch(regs));
    case L_rt_sigreturn:
        regs->eax = SYS_SIGRETURN;
        return 0;
    case L_kill:   regs->eax = SYS_KILL; return 0;           // same arg order
    case L_tgkill: regs->eax = SYS_KILL; regs->ebx = a2; regs->ecx = a3; return 0;

    // -- TLS ----------------------------------------------------------------------
    case L_set_thread_area: r = lin_set_thread_area(cur, a1); break;
    case L_get_thread_area: {
        uint32_t d[3] = { 7, cur->tls_base, cur->tls_limit };
        r = copy_to_user((void*)a1, d, sizeof(d)) ? 0 : lin_err(14); break;
    }

    // -- sync/wait/poll ---------------------------------------------------------------
    case L_waitpid: case 114 /*wait4*/:
        r = lin_wait(cur, (int32_t)a1, a2, (int32_t)a3);
        if (r == LIN_BLOCK) {
            // Blocking wait: the kernel never preempts CPL=0, so the only
            // safe sleep is returning another process's frame. Rewind eip
            // onto `int 0x80` — when the scheduler wakes us (sleep_ticks or
            // SIGCHLD) the syscall re-runs and re-checks the child.
            cur->sleep_ticks = 2;
            cur->state = PROCESS_STATE_BLOCKED;
            regs->eip -= 2;
            return signal_on_return((registers_t*)process_switch(regs));
        }
        break;
    case 284 /*waitid*/: {
        r = lin_waitid(cur, (int32_t)a1, (int32_t)a2, a3, (int32_t)a4);
        if (r == LIN_BLOCK) {
            cur->sleep_ticks = 2;
            cur->state = PROCESS_STATE_BLOCKED;
            regs->eip -= 2;
            return signal_on_return((registers_t*)process_switch(regs));
        }
        break;
    }
    case L_poll:
        r = lin_poll_once(cur, a1, a2, (int32_t)a3);
        if (r == 0 && (int32_t)a3 != 0) {
            // Nothing ready and caller asked to wait — nap one tick, report a
            // timeout, and let the caller repoll (sees new input next round).
            regs->eax = 0;
            process_sleep(1);
            return signal_on_return((registers_t*)process_switch(regs));
        }
        break;
    case L_epoll_create: r = lin_epoll_create(cur); break;
    case L_epoll_ctl:    r = lin_epoll_ctl(cur, a1, a2, a3, a4); break;
    case L_epoll_wait:
        r = lin_epoll_wait(cur, a1, a2, (int32_t)a3, (int32_t)a4);
        if (r == 0 && (int32_t)a4 != 0) {
            // Nothing ready — nap one tick, report timeout, caller repolls.
            regs->eax = 0;
            process_sleep(1);
            return signal_on_return((registers_t*)process_switch(regs));
        }
        break;
    case L_select: {
        // select(nfds, rfds*, wfds*, efds*, tv*) — mark all valid fds ready.
        int32_t count = 0;
        uint32_t m[32];
        for (int set = 1; set <= 2; set++) {
            uint32_t uset = (set == 1) ? a2 : a3;
            if (!uset) continue;
            uint32_t words = (a1 + 31) / 32;
            if (words > 32) words = 32;
            if (!copy_from_user(m, (const void*)uset, words * 4)) { r = lin_err(14); goto done; }
            for (uint32_t w = 0; w < words; w++) {
                uint32_t bits = m[w];
                m[w] = 0;
                while (bits) {
                    int b = __builtin_ctz(bits); bits &= bits - 1;
                    uint32_t fdn = w * 32 + b;
                    if (fdn >= PROC_MAX_FDS) continue;
                    proc_fd_t* f = &cur->fd_table[fdn];
                    if (!f->in_use) continue;
                    if (set == 1 && f->is_console && !posix_stdin_has_data()) continue;
                    m[w] |= 1u << b; count++;
                }
            }
            if (!copy_to_user((void*)uset, m, words * 4)) { r = lin_err(14); goto done; }
        }
        {
            uint32_t tv[2] = {0, 0};
            if (a5) copy_to_user((void*)a5, tv, 8);
        }
        r = count; break;
    }

    // -- misc ----------------------------------------------------------------------
    case L_socketcall: return lin_socketcall(regs);
    case L_futex: {
        uint32_t op = a2 & 0x7F;
        if (op == 0 || op == 9) {                           // WAIT / WAIT_BITSET
            int fr = futex_wait_current(a1, a3);
            if (fr < 0) { r = lin_err(-fr); break; }        // EAGAIN / EFAULT
            // Blocked on (pd,uaddr) — eax=0 is what a woken waiter sees.
            // Timeout waits degrade to unbounded: musl's contended-lock
            // paths are infinite, so only timedwait() callers notice.
            regs->eax = 0;
            return signal_on_return((registers_t*)process_switch(regs));
        } else if (op == 1 || op == 10) {                   // WAKE / WAKE_BITSET
            r = futex_wake(cur, a1, (int32_t)a3);
        } else r = lin_err(38);
        break;
    }
    case L_getrandom: {
        // Fill with a cheap xorshift keyed off ticks+addr — adequate for a
        // hobby kernel; busybox uses this for seeding only.
        uint8_t kb[128];
        uint32_t n2 = a2 > sizeof(kb) ? sizeof(kb) : a2;
        uint32_t x = timer_ticks ^ (a1 * 2654435761u) ^ (uint32_t)cur;
        for (uint32_t i = 0; i < n2; i++) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            kb[i] = (uint8_t)x;
        }
        r = copy_to_user((void*)a1, kb, n2) ? (int32_t)n2 : lin_err(14); break;
    }
    case L_ptrace: r = lin_err(1); break;
    case L_mount: case L_syslog: case L_modify_ldt:
        r = lin_err(38); break;
    case L_statx: r = lin_statx(cur, (int32_t)a1, (const char*)a2, a3, a5); break;
    default:
        serial_write_string("LINUX: unimplemented syscall ");
        serial_write_hex(n);
        serial_write_string("\r\n");
        r = lin_err(38); break;
    }
done:
    regs->eax = (uint32_t)r;
    return signal_on_return(regs);
}
