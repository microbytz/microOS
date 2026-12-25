; Flat i386 code for the ELF permissions boot test. DATA_VA is a separate RW page.
bits 32
org 0x08040000
%define DATA_VA 0x08041000

mov byte [DATA_VA], 42
cmp byte [DATA_VA], 42
jne failed
%ifdef FAULT
    mov eax, 24
    mov ebx, 1
    mov ecx, ready
    mov edx, ready_end - ready
    int 0x80
    mov byte [0x08040000], 0x90
    jmp failed
%else
    ; Let the faulting process run first, then report continued execution.
    mov eax, 11
    mov ebx, 30
    int 0x80
    mov eax, 24
    mov ebx, 1
    mov ecx, healthy
    mov edx, healthy_end - healthy
    int 0x80
    xor ebx, ebx
    jmp finish
%endif
failed:
mov eax, 24
mov ebx, 1
mov ecx, failure
mov edx, failure_end - failure
int 0x80
mov ebx, 1
finish:
mov eax, 12
int 0x80
halt_loop: jmp halt_loop
ready: db 'ELFPROT:attempt', 10
ready_end:
healthy: db 'ELFPROT:healthy', 10
healthy_end:
failure: db 'ELFPROT:FAIL', 10
failure_end:
