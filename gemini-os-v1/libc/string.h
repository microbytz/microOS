#ifndef GEMLIBC_STRING_H
#define GEMLIBC_STRING_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

int   strlen(const char* s);
void* memcpy(void* d, const void* s, unsigned n);
void* memset(void* d, int c, unsigned n);
void* memmove(void* d, const void* s, unsigned n);
int   memcmp(const void* a, const void* b, unsigned n);
void* memchr(const void* s, int c, unsigned n);
void* memrchr(const void* s, int c, unsigned n);
int   strcmp(const char* a, const char* b);
int   strcoll(const char* a, const char* b);
int   strncmp(const char* a, const char* b, unsigned n);
char* strcpy(char* d, const char* s);
char* strncpy(char* d, const char* s, unsigned n);
char* strcat(char* d, const char* s);
char* strncat(char* d, const char* s, unsigned n);
char* strchr(const char* s, int c);
char* strrchr(const char* s, int c);
char* strstr(const char* h, const char* n);
unsigned strspn(const char* s, const char* accept);
unsigned strcspn(const char* s, const char* reject);
char* strpbrk(const char* s, const char* accept);
char* strtok(char* s, const char* delim);
char* strdup(const char* s);
const char* strerror(int e);
int strcasecmp(const char* a, const char* b);
int strncasecmp(const char* a, const char* b, unsigned n);
#ifdef __cplusplus
}
#endif
#endif
