#ifndef SETJMP_H
#define SETJMP_H
// jmp_buf layout: ebx, esi, edi, ebp, esp, eip (6 words, i386 cdecl).
typedef int jmp_buf[6];
#ifdef __cplusplus
extern "C" {
#endif
int  setjmp(jmp_buf env);
void longjmp(jmp_buf env, int val);
/* PHP/Zend uses the POSIX sig* variants; no signal mask
   exists here so they alias the plain setjmp/longjmp. */
typedef jmp_buf sigjmp_buf;
#define sigsetjmp(env, savemask) setjmp(env)
#define siglongjmp(env, val) longjmp(env, val)
#ifdef __cplusplus
}
#endif
#endif
