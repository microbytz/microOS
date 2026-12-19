#ifndef GEMLIBC_CTYPE_H
#define GEMLIBC_CTYPE_H
#ifdef __cplusplus
extern "C" {
#endif

int isdigit(int c);
int isalpha(int c);
int isalnum(int c);
int isspace(int c);
int isupper(int c);
int islower(int c);
int isxdigit(int c);
int ispunct(int c);
int isblank(int c);
int iscntrl(int c);
int isgraph(int c);
int isprint(int c);
#define isascii(c) (((c) & ~0177) == 0)
int toupper(int c);
int tolower(int c);
#ifdef __cplusplus
}
#endif
#endif
