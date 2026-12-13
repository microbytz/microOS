#ifndef GEMLIBC_WCHAR_H
#define GEMLIBC_WCHAR_H
/* minimal wchar.h for gemlibc — declarations only; implementations live in
   the apps that need them (python_port/pycompat.c) to keep libc.o stable. */
#include "stddef.h"
#ifndef __cplusplus
#ifndef _WCHAR_T_DEFINED
#define _WCHAR_T_DEFINED
typedef __WCHAR_TYPE__ wchar_t;   /* matches compiler L"" literals */
#endif
#endif
#include "stdarg.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef WCHAR_MIN
#define WCHAR_MIN 0
#define WCHAR_MAX 0x7fffffff
#endif

typedef unsigned int wint_t;

int wcscmp(const wchar_t*, const wchar_t*);
int wcsncmp(const wchar_t*, const wchar_t*, size_t);
size_t wcslen(const wchar_t*);
wchar_t* wcscpy(wchar_t*, const wchar_t*);
wchar_t* wcsncpy(wchar_t*, const wchar_t*, size_t);
wchar_t* wcscat(wchar_t*, const wchar_t*);
wchar_t* wcsncat(wchar_t*, const wchar_t*, size_t);
wchar_t* wcschr(const wchar_t*, wchar_t);
wchar_t* wcsrchr(const wchar_t*, wchar_t);
wchar_t* wcsstr(const wchar_t*, const wchar_t*);
wchar_t* wcstok(wchar_t*, const wchar_t*, wchar_t**);
wchar_t* wmemcpy(wchar_t*, const wchar_t*, size_t);
wchar_t* wmemmove(wchar_t*, const wchar_t*, size_t);
wchar_t* wmemset(wchar_t*, wchar_t, size_t);
int wmemcmp(const wchar_t*, const wchar_t*, size_t);
wchar_t* wmemchr(const wchar_t*, wchar_t, size_t);
double wcstod(const wchar_t*, wchar_t**);
long wcstol(const wchar_t*, wchar_t**, int);
unsigned long wcstoul(const wchar_t*, wchar_t**, int);
long long wcstoll(const wchar_t*, wchar_t**, int);
unsigned long long wcstoull(const wchar_t*, wchar_t**, int);
float wcstof(const wchar_t*, wchar_t**);
struct tm;
size_t wcsftime(wchar_t*, size_t, const wchar_t*, const struct tm*);
size_t wcstombs(char*, const wchar_t*, size_t);
size_t mbstowcs(wchar_t*, const char*, size_t);
int wctomb(char*, wchar_t);
int mbtowc(wchar_t*, const char*, size_t);
size_t mbrtowc(wchar_t*, const char*, size_t, void*);
size_t wcrtomb(char*, wchar_t, void*);
size_t mbrlen(const char*, size_t, void*);
int wcscoll_l(const wchar_t*, const wchar_t*, void*);
int wcswidth(const wchar_t*, size_t);
int wcwidth(wchar_t);
int swprintf(wchar_t*, size_t, const wchar_t*, ...);
int vswprintf(wchar_t*, size_t, const wchar_t*, va_list);
int wcsncasecmp(const wchar_t*, const wchar_t*, size_t);
int wcscasecmp(const wchar_t*, const wchar_t*);
long double wcstold(const wchar_t*, wchar_t**);
size_t wcsxfrm(wchar_t*, const wchar_t*, size_t);
int wcscoll(const wchar_t*, const wchar_t*);
wchar_t* wcsdup(const wchar_t*);
struct tm;   /* incomplete ok for decl */
#undef wint_t_dummy_never_defined
#ifdef __cplusplus
}
#endif
#endif
