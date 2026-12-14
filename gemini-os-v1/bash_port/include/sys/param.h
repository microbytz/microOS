#ifndef SYS_PARAM_H
#define SYS_PARAM_H
#include <limits.h>
#ifndef MAXPATHLEN
#define MAXPATHLEN 1024
#endif
#ifndef MAXHOSTNAMELEN
#define MAXHOSTNAMELEN 64
#endif
#define NOFILE 256
#ifndef howmany
#define howmany(x,y) (((x)+((y)-1))/(y))
#endif
#endif
