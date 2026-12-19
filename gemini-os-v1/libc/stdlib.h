#ifndef GEMLIBC_STDLIB_H
#define GEMLIBC_STDLIB_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

void* malloc(unsigned n);
void  free(void* p);
void* calloc(unsigned n, unsigned sz);
void* realloc(void* p, unsigned n);
int   abs(int x);
long  labs(long x);
long long llabs(long long x);
long  strtol(const char* s, char** end, int base);
unsigned long strtoul(const char* s, char** end, int base);
double strtod(const char* s, char** end);
void  qsort(void* base, unsigned nmemb, unsigned size,
            int (*cmp)(const void*, const void*));
void* bsearch(const void* key, const void* base, unsigned nmemb, unsigned size,
              int (*cmp)(const void*, const void*));
int   rand(void);
void  srand(unsigned s);
int   rand_r(unsigned* s);
float strtof(const char* s, char** end);
double atof(const char* s);
char* getenv(const char* name);
int   setenv(const char* name, const char* value, int overwrite);
int   unsetenv(const char* name);
int   putenv(char* string);
int   mblen(const char* s, size_t n);
size_t mbrlen(const char* s, size_t n, void* ps);
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
void  exit(int rc) __attribute__((noreturn));
int   system(const char* cmd);
int   execvp(const char* file, char* const argv[]);
void  _exit(int rc) __attribute__((noreturn));
void  abort(void) __attribute__((noreturn));
int   atoi(const char* s);
long  atol(const char* s);
long long strtoll(const char* s, char** end, int base);
unsigned long long strtoull(const char* s, char** end, int base);
long long strtoimax(const char* s, char** end, int base);
unsigned long long strtoumax(const char* s, char** end, int base);
int   sbrk(int incr);
int   getpid(void);
int   fork(void);
int   execve(const char* path, char** argv, char** envp);
int   wait(int* status);
int   kill(int pid, int sig);
unsigned sleep(unsigned sec);
int   usleep(unsigned usec);
#ifdef __cplusplus
}
#endif
#endif
