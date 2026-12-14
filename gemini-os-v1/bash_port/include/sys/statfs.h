#ifndef SYS_STATFS_H
#define SYS_STATFS_H
struct statfs { long f_type; long f_bsize; long f_blocks; long f_bfree; long f_bavail; };
int statfs(const char*, struct statfs*);
#endif
