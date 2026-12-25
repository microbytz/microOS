; Exercise sbrk rollback across a page-table boundary after injected failure.
bits 32
org 0x08040000

mov eax, 22
mov ebx, 0x401000
int 0x80
cmp eax, -1
jne failed
; The failed request must leave the break unchanged.
mov eax, 22
xor ebx, ebx
int 0x80
cmp eax, 0x40000000
jne failed
; A second request crosses the same boundary successfully.
mov eax, 22
mov ebx, 0x401000
int 0x80
cmp eax, 0x40000000
jne failed
mov dword [0x40000000], 42
mov dword [0x40400000], 43
mov eax, 22
mov ebx, -0x401000
int 0x80
cmp eax, 0x40401000
jne failed
mov eax, 22
xor ebx, ebx
int 0x80
cmp eax, 0x40000000
jne failed
mov ecx, success
mov edx, success_end - success
jmp report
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
success: db 'OOMTEST:passed', 10
success_end:
failure: db 'OOMTEST:FAIL', 10
failure_end:
