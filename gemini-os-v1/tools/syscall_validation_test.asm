; Check GUI output permissions, invalid ranges and low-page mapping limits.
bits 32
org 0x08040000
%define DATA_VA 0x08041000

mov eax, 6
mov ebx, 20
mov ecx, 20
mov edx, (100 << 16) | 100
mov esi, title
int 0x80
test eax, eax
jz failed
mov ebp, eax

; The readback destination must be writable for the entire range.
mov edi, 0x08040000
call read_pixel
cmp eax, -14
jne failed
mov edi, 0x08040ffe
call read_pixel
cmp eax, -14
jne failed
mov edi, 0xfffffffe
call read_pixel
cmp eax, -14
jne failed
mov edi, 0x00100000
call read_pixel
cmp eax, -14
jne failed
mov edi, DATA_VA
call read_pixel
test eax, eax
jnz failed

; Fixed low mappings must not replace arbitrary identity mappings.
mov eax, 71
mov ebx, 0x00400000
int 0x80
cmp eax, -22
jne failed
mov eax, 71
mov ebx, 0x00001000
int 0x80
test eax, eax
jnz failed
mov eax, 71
mov ebx, 0x00001000
int 0x80
cmp eax, -17
jne failed
mov ecx, success
mov edx, success_end - success
jmp report

read_pixel:
mov eax, 82
mov ebx, ebp
xor ecx, ecx
xor edx, edx
mov esi, 0x00010001
int 0x80
ret
failed:
mov ecx, failure
mov edx, failure_end - failure
report:
mov eax, 24
mov ebx, 1
int 0x80
mov eax, 12
xor ebx, ebx
int 0x80
halt_loop: jmp halt_loop
title: db 'Validation test', 0
success: db 'VALIDTEST:passed', 10
success_end:
failure: db 'VALIDTEST:FAIL', 10
failure_end:
