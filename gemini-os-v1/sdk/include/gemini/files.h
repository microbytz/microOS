#ifndef GEMINI_FILES_H
#define GEMINI_FILES_H

// File and directory syscalls. flags use GK_OPEN_* values; mode is accepted
// by the ABI shape but currently ignored by the kernel.
//
// Shared /APPDATA is writable by ring-3 applications. Private storage lives
// under /APPPRIVATE/<32 uppercase hex digits>; gk_private_dir returns that
// prefix without a trailing slash, and only the owning app can access it.

#include <stdint.h>
#include "gemkit.h"
#include "errors.h"

// struct stat subset implemented by the kernel ABI: mode, size, inode.
typedef struct {
    uint32_t mode;
    uint32_t size;
    uint32_t ino;
} gk_stat_t;

#define GK_S_IFMT  0xF000u
#define GK_S_IFREG 0x8000u
#define GK_S_IFDIR 0x4000u
#define GK_S_IFCHR 0x2000u
#define GK_S_ISREG(m)  (((m) & GK_S_IFMT) == GK_S_IFREG)
#define GK_S_ISDIR(m)  (((m) & GK_S_IFMT) == GK_S_IFDIR)
#define GK_S_ISCHR(m)  (((m) & GK_S_IFMT) == GK_S_IFCHR)

#define GK_DT_UNKNOWN 0u
#define GK_DT_DIR     4u
#define GK_DT_REG     8u

static inline int32_t gk_write(int fd, const void* buf, uint32_t len) {
    return (int32_t)gk_syscall5(GK_SYS_WRITE, (uint32_t)fd,
        GK_PTR32(buf), len, 0, 0);
}

static inline int32_t gk_read(int fd, void* buf, uint32_t len) {
    return (int32_t)gk_syscall5(GK_SYS_READ, (uint32_t)fd,
        GK_PTR32(buf), len, 0, 0);
}

static inline int32_t gk_open(const char* path, uint32_t flags) {
    return (int32_t)gk_syscall5(GK_SYS_OPEN,
        GK_PTR32(path), flags, 0, 0, 0);
}

static inline int32_t gk_close(int fd) {
    return (int32_t)gk_syscall5(GK_SYS_CLOSE, (uint32_t)fd, 0, 0, 0, 0);
}

static inline int32_t gk_lseek(int fd, int32_t offset, uint32_t whence) {
    return (int32_t)gk_syscall5(GK_SYS_LSEEK, (uint32_t)fd,
        (uint32_t)offset, whence, 0, 0);
}

static inline int32_t gk_seek(int fd, int32_t offset, uint32_t whence) {
    return gk_lseek(fd, offset, whence);
}

static inline int32_t gk_stat(const char* path, gk_stat_t* st) {
    return (int32_t)gk_syscall5(GK_SYS_STAT,
        GK_PTR32(path), GK_PTR32(st), 0, 0, 0);
}

static inline int32_t gk_fstat(int fd, gk_stat_t* st) {
    return (int32_t)gk_syscall5(GK_SYS_FSTAT, (uint32_t)fd,
        GK_PTR32(st), 0, 0, 0);
}

static inline int32_t gk_mkdir(const char* path) {
    return (int32_t)gk_syscall5(GK_SYS_MKDIR,
        GK_PTR32(path), 0, 0, 0, 0);
}

static inline int32_t gk_rmdir(const char* path) {
    return (int32_t)gk_syscall5(GK_SYS_RMDIR,
        GK_PTR32(path), 0, 0, 0, 0);
}

static inline int32_t gk_unlink(const char* path) {
    return (int32_t)gk_syscall5(GK_SYS_UNLINK,
        GK_PTR32(path), 0, 0, 0, 0);
}

static inline int32_t gk_rename(const char* old_path, const char* new_path) {
    return (int32_t)gk_syscall5(GK_SYS_RENAME,
        GK_PTR32(old_path), GK_PTR32(new_path), 0, 0, 0);
}

static inline int32_t gk_truncate(const char* path, uint32_t length) {
    return (int32_t)gk_syscall5(GK_SYS_TRUNCATE,
        GK_PTR32(path), length, 0, 0, 0);
}

static inline int32_t gk_ftruncate(int fd, uint32_t length) {
    return (int32_t)gk_syscall5(GK_SYS_FTRUNCATE, (uint32_t)fd, length, 0, 0, 0);
}

static inline int32_t gk_dup(int fd) {
    return (int32_t)gk_syscall5(GK_SYS_DUP2, (uint32_t)fd, 0xFFFFFFFFu, 0, 0, 0);
}

static inline int32_t gk_dup2(int old_fd, int new_fd) {
    return (int32_t)gk_syscall5(GK_SYS_DUP2, (uint32_t)old_fd,
        (uint32_t)new_fd, 0, 0, 0);
}

// Emits packed records: u32 ino | u16 reclen | u8 type | char name[] | pad.
// Use reclen to walk the buffer; count is the byte capacity of buf.
static inline int32_t gk_getdents(int fd, void* buf, uint32_t count) {
    return (int32_t)gk_syscall5(GK_SYS_GETDENTS, (uint32_t)fd,
        GK_PTR32(buf), count, 0, 0);
}

static inline int32_t gk_pipe(int fds_out[2]) {
    return (int32_t)gk_syscall5(GK_SYS_PIPE,
        GK_PTR32(fds_out), 0, 0, 0, 0);
}

// Returns the user pointer value on success (nonzero), or negative errno.
static inline int32_t gk_getcwd(char* buf, uint32_t len) {
    return (int32_t)gk_syscall5(GK_SYS_GETCWD,
        GK_PTR32(buf), len, 0, 0, 0);
}

static inline int32_t gk_chdir(const char* path) {
    return (int32_t)gk_syscall5(GK_SYS_CHDIR,
        GK_PTR32(path), 0, 0, 0, 0);
}

// Writes the private directory prefix (/APPPRIVATE/<32 uppercase hex digits>)
// into buf, with no trailing slash. Returns 0 on success or a negative error.
static inline int32_t gk_private_dir(char* buf, uint32_t len) {
    return (int32_t)gk_syscall5(GK_SYS_PRIVATE_DIR,
        GK_PTR32(buf), len, 0, 0, 0);
}

#endif
