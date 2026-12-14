#ifndef WCTYPE_H
#define WCTYPE_H
#include <ctype.h>
typedef unsigned int wint_t;
typedef unsigned int wctype_t;
#ifdef __cplusplus
extern "C" {
#endif
static inline int iswalnum(wint_t c) { return isalnum(c & 0xFF); }
static inline int iswalpha(wint_t c) { return isalpha(c & 0xFF); }
static inline int iswblank(wint_t c) { return c == ' ' || c == '\t'; }
static inline int iswcntrl(wint_t c) { return iscntrl(c & 0xFF); }
static inline int iswdigit(wint_t c) { return isdigit(c & 0xFF); }
static inline int iswgraph(wint_t c) { return isgraph(c & 0xFF); }
static inline int iswlower(wint_t c) { return islower(c & 0xFF); }
static inline int iswprint(wint_t c) { return isprint(c & 0xFF); }
static inline int iswpunct(wint_t c) { return ispunct(c & 0xFF); }
static inline int iswspace(wint_t c) { return isspace(c & 0xFF); }
static inline int iswupper(wint_t c) { return isupper(c & 0xFF); }
static inline int iswxdigit(wint_t c) { return isxdigit(c & 0xFF); }
static inline int towlower(wint_t c) { return tolower(c & 0xFF); }
static inline int towupper(wint_t c) { return toupper(c & 0xFF); }
#ifdef __cplusplus
}
#endif
#endif
