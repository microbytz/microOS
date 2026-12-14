#ifndef GEMLIBC_STDIO_H
#define GEMLIBC_STDIO_H
#ifdef __cplusplus
extern "C" {
#endif

typedef int FILE;
int printf(const char* fmt, ...);
int snprintf(char* buf, unsigned size, const char* fmt, ...);
int vsnprintf(char* buf, unsigned size, const char* fmt, void* ap);
int sprintf(char* buf, const char* fmt, ...);
int sscanf(const char* s, const char* fmt, ...);
int vsscanf(const char* s, const char* fmt, void* ap);
int puts(const char* s);
int putchar(int c);
int fputs(const char* s, FILE* f);
int write(int fd, const void* buf, unsigned len);
int read(int fd, void* buf, unsigned len);
int isatty(int fd);
int getchar(void);
char* fgets(char* buf, int n, FILE* f);

// open flags — O_RDONLY/O_WRONLY/O_RDWR/O_CREAT/O_EXCL/O_TRUNC/O_APPEND
int   open(const char* path, int flags, ...);
int   close(int fd);
int   lseek(int fd, int off, int whence);

extern FILE *stdin, *stdout, *stderr;
FILE* fopen(const char* path, const char* mode);
FILE* fdopen(int fd, const char* mode);
int   fclose(FILE* f);
unsigned fread(void* p, unsigned sz, unsigned n, FILE* f);
unsigned fwrite(const void* p, unsigned sz, unsigned n, FILE* f);
int   fseek(FILE* f, int off, int whence);
int   ungetc(int c, FILE* f);
FILE* freopen(const char* path, const char* mode, FILE* f);
int   fgetc(FILE* f);
int   getc(FILE* f);
int   fputc(int c, FILE* f);
int   putc(int c, FILE* f);
int   feof(FILE* f);
int   ferror(FILE* f);
void  clearerr(FILE* f);
#define BUFSIZ 512
#define _IONBF 2
#define _IOLBF 1
#define _IOFBF 0
int   setvbuf(FILE* f, char* buf, int mode, unsigned size);
FILE* tmpfile(void);
#define L_tmpnam 32
char* tmpnam(char* s);
int   fprintf(FILE* f, const char* fmt, ...);
void  setbuf(FILE* f, char* buf);
int   vfprintf(FILE* f, const char* fmt, void* ap);
int   fflush(FILE* f);
#define rewind(f) ((void)fseek(f, 0, SEEK_SET))
int   ftell(FILE* f);
int   fileno(FILE* f);
int   fsync(int fd);
int   fdatasync(int fd);
int   remove(const char* path);
int   rename(const char* oldpath, const char* newpath);
int   getline(char** lineptr, unsigned* n, FILE* f);
int   fscanf(FILE* f, const char* fmt, ...);
int   vfscanf(FILE* f, const char* fmt, void* ap);
int   scanf(const char* fmt, ...);
#define EOF -1
#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif

#include "time.h"

// pipes / fd redirection
int pipe(int fds[2]);
int dup2(int oldfd, int newfd);
int dup(int oldfd);

// directories
struct dirent { unsigned d_ino; char d_name[64]; unsigned char d_type; };
typedef struct DIR_ DIR;
DIR* opendir(const char* path);
int  closedir(DIR* d);
struct dirent* readdir(DIR* d);
#define DT_UNKNOWN 0
#define DT_DIR 4
#define DT_REG 8
#ifdef __cplusplus
}
#endif
#endif
