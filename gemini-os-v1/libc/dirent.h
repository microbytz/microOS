#ifndef DIRENT_H
#define DIRENT_H
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif
struct dirent;
typedef struct DIR_ DIR;
DIR* opendir(const char* path);
int  closedir(DIR* d);
struct dirent* readdir(DIR* d);
void   rewinddir(DIR* d);
long   telldir(DIR* d);
void   seekdir(DIR* d, long pos);
#ifndef DT_DIR
#define DT_DIR 4
#define DT_REG 8
#endif
#ifdef __cplusplus
}
#endif
#endif
