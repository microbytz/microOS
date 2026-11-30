#ifndef SETJMP_H
#define SETJMP_H
// jmp_buf layout: ebx, esi, edi, ebp, esp, eip (6 words, i386 cdecl).
typedef int jmp_buf[6];
#ifdef __cplusplus
extern "C" {
#endif
int  setjmp(jmp_buf env);
void longjmp(jmp_buf env, int val);
#ifdef __cplusplus
}
#endif
#endif
