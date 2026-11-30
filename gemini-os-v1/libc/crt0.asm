; POSIX app entry — ELF _start. The kernel stack layout at entry:
;   esp -> [argc][argv0][argv1]...[NULL][envp0]...[NULL][auxv AT_NULL]
; We hand the raw stack pointer to c_start which unpacks it.
[bits 32]
section .text
global _start
extern _c_start

_start:
    mov  eax, esp          ; eax = pointer to argc
    push eax
    call _c_start          ; never returns (calls exit)
.hang:
    hlt
    jmp .hang
