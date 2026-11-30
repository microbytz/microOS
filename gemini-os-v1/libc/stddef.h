#ifndef STDDEF_H
#define STDDEF_H
typedef unsigned int size_t;
typedef int ptrdiff_t;
typedef int intptr_t;
typedef long long intmax_t;
#ifdef __cplusplus
using nullptr_t = decltype(nullptr);
#endif
#ifndef NULL
#ifdef __cplusplus
#define NULL 0
#else
#define NULL ((void*)0)
#endif
#endif
#define offsetof(t, m) __builtin_offsetof(t, m)
#endif
