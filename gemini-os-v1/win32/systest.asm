; SYSTEST v2 — system() through busybox sh, staged diagnosis.
; Stage 1: simple command. Even this proves the shell route — the
; first-token fallback cannot exec "echo" (no ECHO.EXE exists), so rc==0
; is only possible through busybox sh.
; Stage 2: pipe semantics. Printed separately so a hang in stage 2 still
; leaves the stage-1 evidence in the serial log.
BITS 32
org 0x401000

%define IAT(i)  [0x41414100 + (i)*4]
%define I_printf    0          ; msvcrt — cdecl
%define I_system    1          ; msvcrt system — cdecl
%define I_Exit      2          ; kernel32 ExitProcess — stdcall 1

entry:
        push    msg_begin
        call    IAT(I_printf)
        add     esp, 4

        push    cmd1
        call    IAT(I_system)
        add     esp, 4
        mov     ebx, eax                     ; rc1
        push    ebx
        push    fmt_rc1
        call    IAT(I_printf)
        add     esp, 8

        push    cmd2
        call    IAT(I_system)
        add     esp, 4
        mov     esi, eax                     ; rc2
        push    esi
        push    fmt_rc2
        call    IAT(I_printf)
        add     esp, 8

        or      ebx, esi                     ; both must be 0
        jnz     .fail
        push    fmt_pass
        call    IAT(I_printf)
        add     esp, 4
        push    0
        call    IAT(I_Exit)
.fail:
        push    fmt_fail
        call    IAT(I_printf)
        add     esp, 4
        push    1
        call    IAT(I_Exit)

msg_begin: db 'SYSTEST: begin',10,0
cmd1:      db 'echo SYSTESTSIMPLE',0
cmd2:      db 'echo SYSTESTPIPE | cat',0
fmt_rc1:   db 'SYSTEST: rc1=%d',10,0
fmt_rc2:   db 'SYSTEST: rc2=%d',10,0
fmt_pass:  db 'SYSTEST: PASS',10,0
fmt_fail:  db 'SYSTEST: FAIL',10,0
