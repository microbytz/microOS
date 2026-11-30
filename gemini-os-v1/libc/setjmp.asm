; libc/setjmp.asm — i386 setjmp/longjmp for Gemini OS apps (cdecl).
; jmp_buf = int[6]: {ebx, esi, edi, ebp, esp, eip}
; On i386pe/COFF targets, C symbols are _name.
global _setjmp
global _longjmp
section .text

; int setjmp(jmp_buf env)
_setjmp:
    mov     eax, [esp + 4]      ; env
    mov     [eax + 0],  ebx
    mov     [eax + 4],  esi
    mov     [eax + 8],  edi
    mov     [eax + 12], ebp
    lea     ecx, [esp + 4]      ; esp at caller's frame (after ret addr popped)
    mov     [eax + 16], ecx
    mov     ecx, [esp]          ; return eip
    mov     [eax + 20], ecx
    xor     eax, eax            ; direct call returns 0
    ret

; void longjmp(jmp_buf env, int val)
_longjmp:
    mov     edx, [esp + 4]      ; env
    mov     eax, [esp + 8]      ; val
    test    eax, eax
    jnz     .have_val
    mov     eax, 1              ; longjmp(env,0) returns 1 in setjmp
.have_val:
    mov     ebx, [edx + 0]
    mov     esi, [edx + 4]
    mov     edi, [edx + 8]
    mov     ebp, [edx + 12]
    mov     esp, [edx + 16]
    jmp     dword [edx + 20]    ; resume at saved eip with eax=val
