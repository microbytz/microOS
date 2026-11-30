; lchild.asm — tiny Linux i386 binary: execve target for LEXEC.ELF and
; busybox-sh spawn tests. Writes a marker and exits with status 42.
BITS 32
org 0x08048000
%define SYS_write      4
%define SYS_exit_group 252
section .text
global _start
_start:
    mov eax, SYS_write
    mov ebx, 1
    mov ecx, msg
    mov edx, msg_len
    int 0x80
    mov eax, SYS_exit_group
    mov ebx, 42
    int 0x80
section .data
msg: db "EXEC-CHILD-OK", 10
msg_len equ $ - msg
