#ifndef GEMINI_NIM_COMPAT_H
#define GEMINI_NIM_COMPAT_H
#include <stdio.h>
/* Nim's Linux backend uses the large-file stdio names. Gemini offsets are 32-bit. */
long long ftello(FILE *file);
int fseeko(FILE *file, long long offset, int whence);
#endif
