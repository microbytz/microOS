#ifndef GEMLIBC_LANGINFO_H
#define GEMLIBC_LANGINFO_H
#define CODESET 1
#define D_T_FMT 2
#define D_FMT 3
#define T_FMT 4
#define AM_STR 5
#define PM_STR 6
char* nl_langinfo(int item);
#endif
