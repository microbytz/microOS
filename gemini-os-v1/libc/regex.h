#ifndef GEMLIBC_REGEX_H
#define GEMLIBC_REGEX_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

#define REG_EXTENDED 0x01
#define REG_ICASE    0x02
#define REG_NOSUB    0x04
#define REG_NEWLINE  0x08
#define REG_NOTBOL   0x01
#define REG_NOTEOL   0x02
#define REG_OK        0
#define REG_NOMATCH   1
#define REG_BADPAT    2
#define REG_ESPACE   12
#define REG_ENOSYS   38

typedef struct { int rm_so, rm_eo; } regmatch_t;
typedef struct { uint16_t* ins; int nins; int nsub; int flags; } regex_t;

int    regcomp(regex_t* re, const char* pat, int flags);
int    regexec(const regex_t* re, const char* str, size_t nmatch,
               regmatch_t pmatch[], int eflags);
size_t regerror(int code, const regex_t* re, char* buf, size_t n);
void   regfree(regex_t* re);

#ifdef __cplusplus
}
#endif
#endif
