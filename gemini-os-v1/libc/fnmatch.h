#ifndef GEMLIBC_FNMATCH_H
#define GEMLIBC_FNMATCH_H
#ifdef __cplusplus
extern "C" {
#endif

#define FNM_PATHNAME 0x01
#define FNM_NOESCAPE 0x02
#define FNM_PERIOD   0x04
#define FNM_NOMATCH  1

int fnmatch(const char* pat, const char* str, int flags);

#ifdef __cplusplus
}
#endif
#endif
