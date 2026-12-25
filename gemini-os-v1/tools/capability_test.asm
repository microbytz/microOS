bits 32
org 0x08040000
start:
    mov eax, 83                 ; global keyboard injection must be denied
    mov ebx, input
    mov ecx, 1
    int 0x80
    cmp eax, -1
    jne failed
    mov eax, 48                 ; socket(AF_INET, SOCK_STREAM)
    mov ebx, 2
    mov ecx, 1
    int 0x80
    cmp eax, 0
    jl denied
    mov ebx, eax
    mov eax, 27
    int 0x80
    mov ecx, allowed
    mov edx, allowed_len
    jmp report
denied:
    mov ecx, blocked
    mov edx, blocked_len
    jmp report
failed:
    mov ecx, failure
    mov edx, failure_len
report:
    mov eax, 24
    mov ebx, 1
    int 0x80
    mov eax, 12
    xor ebx, ebx
    int 0x80
input db 'x'
allowed db 'CAPTEST:network allowed', 10
allowed_len equ $ - allowed
blocked db 'CAPTEST:network denied', 10
blocked_len equ $ - blocked
failure db 'CAPTEST:FAIL keyboard', 10
failure_len equ $ - failure
