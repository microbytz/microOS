; Spawn and reap repeated faults, checking the reported signal each time.
bits 32
org 0x08040000

mov ebp, 12
next_child:
mov eax, 47
mov ebx, path
xor ecx, ecx
int 0x80
test eax, eax
jle failed
mov esi, eax
wait_child:
mov eax, 41
mov ebx, esi
int 0x80
cmp eax, -11
jne reaped
mov eax, 11
mov ebx, 1
int 0x80
jmp wait_child
reaped:
cmp eax, 0x4000000b
jne failed
dec ebp
jnz next_child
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
path: db '/APPS/PROTECT.ELF', 0
success: db 'CRASHTEST:passed', 10
success_end:
failure: db 'CRASHTEST:FAIL', 10
failure_end:
