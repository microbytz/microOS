#ifndef PTHREAD_H
#define PTHREAD_H
/* Stub pthread.h for gemini: single-threaded OS, no real threads.
   Nim's generated code only needs the pthread_mutex_t TYPE for a
   struct member in MemRegion; no pthread functions are ever called
   (verified: zero pthread_* calls in nimcache output). */
#include <stddef.h>

typedef int pthread_t;
typedef struct { int __opaque[8]; } pthread_mutex_t;
typedef struct { int __opaque[8]; } pthread_cond_t;
typedef struct { int __opaque[8]; } pthread_rwlock_t;
typedef struct { int __opaque[16]; } pthread_attr_t;
typedef struct { int __opaque[8]; } pthread_mutexattr_t;
typedef struct { int __opaque[8]; } pthread_condattr_t;
typedef struct { int __opaque[8]; } pthread_key_t;
typedef struct { int __opaque[8]; } pthread_once_t;

#define PTHREAD_MUTEX_INITIALIZER { { 0 } }
#define PTHREAD_COND_INITIALIZER { { 0 } }
#define PTHREAD_ONCE_INIT 0

#define PTHREAD_CREATE_JOINABLE 0
#define PTHREAD_CREATE_DETACHED 1

#ifdef __cplusplus
extern "C" {
#endif
int pthread_mutex_init(pthread_mutex_t*, const pthread_mutexattr_t*);
int pthread_mutex_destroy(pthread_mutex_t*);
int pthread_mutex_lock(pthread_mutex_t*);
int pthread_mutex_unlock(pthread_mutex_t*);
int pthread_mutex_trylock(pthread_mutex_t*);
int pthread_create(pthread_t*, const pthread_attr_t*, void*(*)(void*), void*);
int pthread_join(pthread_t, void**);
int pthread_detach(pthread_t);
void pthread_exit(void*);
pthread_t pthread_self(void);
#ifdef __cplusplus
}
#endif
#endif
