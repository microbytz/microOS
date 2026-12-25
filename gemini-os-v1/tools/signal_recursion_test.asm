; A fault handler faults again while SIGSEGV is blocked.
bits 32
org 0x08040000
mov eax, 63
mov ebx, 11
mov ecx, handler
xor edx, edx
int 0x80
test eax, eax
js failed
mov eax, [0]
jmp failed
handler:
mov eax, 24
mov ebx, 1
mov ecx, entered
mov edx, entered_end - entered
int 0x80
mov eax, [0]
jmp failed
failed:
mov eax, 24
mov ebx, 1
mov ecx, failure
mov edx, failure_end - failure
int 0x80
mov eax, 12
mov ebx, 1
int 0x80
jmp $
entered: db 'SIGFAULT:handler', 10
entered_end:
failure: db 'SIGFAULT:FAIL', 10
failure_end:
