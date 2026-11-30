#ifndef STRINGS_H
#define STRINGS_H
#include <string.h>
#ifdef __cplusplus
extern "C" {
#endif
int strcasecmp(const char* a, const char* b);
int strncasecmp(const char* a, const char* b, unsigned n);
#define bzero(p,n) memset(p, 0, n)
#define bcopy(s,d,n) memmove(d, s, n)
#define index(s,c) strchr(s,c)
#define rindex(s,c) strrchr(s,c)
#ifdef __cplusplus
}
#endif
#endif
