#ifndef GEMLIBC_SYS_STAT_H
#define GEMLIBC_SYS_STAT_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef unsigned short mode_t;

// struct stat — matches the kernel's kstat {mode,size,ino} layout.
struct stat {
    uint32_t st_mode;
    uint32_t st_size;
    uint32_t st_ino;
    uint32_t st_mtime;   /* not yet populated by the kernel */
    uint32_t st_ctime;   /* not yet populated by the kernel */
    /* posix-compat extension: zero-filled by the libc stat wrappers,
       never populated by the kernel */
    uint32_t st_dev;
    uint32_t st_nlink;
    uint32_t st_uid;
    uint32_t st_gid;
    uint32_t st_atime;
    uint32_t st_rdev;
    uint32_t st_blksize;
    uint32_t st_blocks;
};

#define S_IFMT   0xF000
#define S_IFIFO  0x1000
#define S_IFCHR  0x2000
#define S_IFDIR  0x4000
#define S_IFBLK  0x6000
#define S_IFREG  0x8000
#define S_IFLNK  0xA000
#define S_IFSOCK 0xC000
#define S_ISDIR(m)  (((m) & S_IFMT) == S_IFDIR)
#define S_ISREG(m)  (((m) & S_IFMT) == S_IFREG)
#define S_ISLNK(m)  (((m) & S_IFMT) == S_IFLNK)
#define S_ISCHR(m)  (((m) & S_IFMT) == S_IFCHR)
#define S_ISBLK(m)  (((m) & S_IFMT) == S_IFBLK)
#define S_ISFIFO(m) (((m) & S_IFMT) == S_IFIFO)
#define S_ISSOCK(m) (((m) & S_IFMT) == S_IFSOCK)
#define S_IRUSR  0400
#define S_IWUSR  0200
#define S_IXUSR  0100
#define S_IRWXU  (S_IRUSR|S_IWUSR|S_IXUSR)
#define S_IRGRP  0040
#define S_IWGRP  0020
#define S_IXGRP  0010
#define S_IROTH  0004
#define S_IWOTH  0002
#define S_IXOTH  0001
#define S_IRWXO  0007
#define S_IRWXG  0070

int stat(const char* path, struct stat* st);
int fstat(int fd, struct stat* st);
int lstat(const char* path, struct stat* st);
int unlink(const char* path);
int mkdir(const char* path, unsigned mode);
char* getcwd(char* buf, unsigned size);
int chdir(const char* path);
int fchmod(int fd, mode_t mode);
char* realpath(const char* path, char* resolved);
/* fileno declared in stdio.h against FILE* */
#ifdef __cplusplus
}
#endif
#endif
