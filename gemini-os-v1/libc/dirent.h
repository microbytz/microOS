#ifndef DIRENT_H
#define DIRENT_H
#ifdef __cplusplus
extern "C" {
#endif
struct dirent { unsigned d_ino; char d_name[64]; unsigned char d_type; };
typedef struct DIR_ DIR;
DIR* opendir(const char* path);
int  closedir(DIR* d);
struct dirent* readdir(DIR* d);
void   rewinddir(DIR* d);
long   telldir(DIR* d);
void   seekdir(DIR* d, long pos);
#ifndef DT_UNKNOWN
#define DT_UNKNOWN 0
#define DT_DIR 4
#define DT_REG 8
#endif
#ifdef __cplusplus
}
#endif
#endif
