// Force-included ahead of QuickJS sources: supplies decls our libc headers
// don't reach through the stock include chain.
#ifndef QJS_PRE_H
#define QJS_PRE_H
#include <sys/types.h>   /* ssize_t */
#include <alloca.h>
#endif
