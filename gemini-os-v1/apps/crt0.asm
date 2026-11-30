[bits 32]
section .text
global _start
extern _app_main

; Ring-3 entry: kernel irets here with the user stack ready.
; When app_main returns we exit via the process_exit syscall.
_start:
    call _app_main
    mov eax, 12          ; SYS_PROCESS_EXIT
    int 0x80
.hang:
    hlt
    jmp .hang
