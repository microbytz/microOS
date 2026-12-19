#ifndef GLOB_H
#define GLOB_H
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    unsigned gl_pathc;
    char**   gl_pathv;
    long     gl_offs;
} glob_t;
#define GLOB_NOMATCH 3
#define GLOB_ERR     4
#define GLOB_APPEND  1
#define GLOB_MARK    2
int  glob(const char* pattern, int flags, int (*errfn)(const char*, int), glob_t* result);
void globfree(glob_t* result);
#ifdef __cplusplus
}
#endif
#endif
