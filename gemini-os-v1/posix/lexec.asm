; lexec.asm — multi-process Linux ABI test: fork() + execve() + waitpid().
; Parent forks; child execve("/APPS/LCHILD.ELF"); parent waits for the
; child to exit(42) and prints PASS.
BITS 32
org 0x08048000
%define SYS_exit    1
%define SYS_fork    2
%define SYS_write   4
%define SYS_waitpid 7
%define SYS_execve  11
section .text
global _start
_start:
    mov eax, SYS_fork
    int 0x80
    test eax, eax
    js  .ffork
    jz  .child
    ; parent: waitpid(child, &status, 0)
    mov ebx, eax
    mov eax, SYS_waitpid
    mov ecx, status
    xor edx, edx
    int 0x80
    test eax, eax
    js  .fwait
    mov eax, [status]
    shr eax, 8                      ; WEXITSTATUS
    cmp eax, 42
    jne .fstatus
    mov esi, msg_pass
    mov edx, msg_pass_len
    call print
    mov eax, SYS_exit
    xor ebx, ebx
    int 0x80
.child:
    mov eax, SYS_execve
    mov ebx, cpath
    mov ecx, cargv
    xor edx, edx
    int 0x80
    mov esi, msg_fexec              ; still here = execve failed
    mov edx, msg_fexec_len
    call print
    mov eax, SYS_exit
    mov ebx, 1
    int 0x80
.ffork:
    mov esi, msg_ffork
    mov edx, msg_ffork_len
    call print
    mov eax, SYS_exit
    mov ebx, 2
    int 0x80
.fwait:
    mov esi, msg_fwait
    mov edx, msg_fwait_len
    call print
    mov eax, SYS_exit
    mov ebx, 3
    int 0x80
.fstatus:
    mov esi, msg_fstatus
    mov edx, msg_fstatus_len
    call print
    mov eax, SYS_exit
    mov ebx, 4
    int 0x80

print:                              ; esi=buf edx=len
    mov eax, SYS_write
    mov ebx, 1
    mov ecx, esi
    int 0x80
    ret

section .data
msg_pass:    db "EXEC: fork+execve+waitpid PASS", 10
msg_pass_len equ $ - msg_pass
msg_ffork:   db "EXEC: FAIL fork", 10
msg_ffork_len equ $ - msg_ffork
msg_fwait:   db "EXEC: FAIL waitpid", 10
msg_fwait_len equ $ - msg_fwait
msg_fstatus: db "EXEC: FAIL status", 10
msg_fstatus_len equ $ - msg_fstatus
msg_fexec:   db "EXEC: FAIL execve", 10
msg_fexec_len equ $ - msg_fexec
cpath:  db "/APPS/LCHILD.ELF", 0
cargv:  dd cpath, 0
status: dd 0
