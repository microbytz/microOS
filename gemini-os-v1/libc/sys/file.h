#ifndef GEMLIBC_SYS_FILE_H
#define GEMLIBC_SYS_FILE_H
// flock(2) constants — gemlibc has no flock(); consumers define a stub.
#define LOCK_SH 1
#define LOCK_EX 2
#define LOCK_NB 4
#define LOCK_UN 8
#endif
