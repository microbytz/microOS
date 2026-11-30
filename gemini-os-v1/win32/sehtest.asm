; SEHTEST — register a real EXCEPTION_REGISTRATION on the stack, fault a
; bad pointer, let the handler fix ctx.Eip and continue; then RaiseException.
BITS 32
org 0x401000

%define IAT(i)  [0x41414100 + (i)*4]
%define I_printf         0
%define I_RaiseException 1
%define I_ExitProcess    2

entry:
        ; ---- test 1: hardware AV, handler fixes eip and continues ----
        mov     eax, [0]                    ; fs:[0] = linear 0 (flat fs)
        push    handler1                    ; ERR.handler @ +4
        push    eax                         ; ERR.prev    @ +0
        mov     [0], esp                    ; fs:[0] = &ERR

        mov     dword [0x00DEAD00], 1       ; boom — access violation
resume_pt:
        mov     eax, [esp]                  ; unlink: esp still points at ERR
        mov     [0], eax
        add     esp, 8

        ; ---- test 2: RaiseException -> handler2 sees code ----
        mov     eax, [0]
        push    handler2
        push    eax
        mov     [0], esp

        push    dword 0                     ; lpArguments = NULL
        push    dword 0                     ; nNumberOfArguments
        push    dword 0                     ; dwExceptionFlags
        push    dword 0xE0C0FFEE            ; dwExceptionCode
        call    IAT(I_RaiseException)       ; stdcall — callee cleans

        mov     eax, [esp]                  ; unlink
        mov     [0], eax
        add     esp, 8

        push    dword fmt_done
        call    IAT(I_printf)
        add     esp, 4
        push    dword 0
        call    IAT(I_ExitProcess)

; handler(rec, est, ctx, dc) — cdecl: plain ret
handler1:
        mov     eax, [esp + 4]              ; rec
        mov     ecx, [eax + 12]             ; rec.addr
        mov     edx, [eax]                  ; rec.code
        push    ecx
        push    edx
        push    dword fmt_seh
        call    IAT(I_printf)
        add     esp, 12
        mov     eax, [esp + 4]
        push    dword [eax + 24]            ; params[1] = fault addr
        push    dword [eax + 16]            ; nparams
        push    dword fmt_sehp
        call    IAT(I_printf)
        add     esp, 12
        mov     eax, [esp + 12]             ; ctx
        mov     dword [eax + 184], resume_pt ; ctx.Eip
        xor     eax, eax                    ; ExceptionContinueExecution
        ret

handler2:
        mov     eax, [esp + 4]
        push    dword [eax]                 ; rec.code
        push    dword fmt_raise
        call    IAT(I_printf)
        add     esp, 8
        xor     eax, eax                    ; continue execution
        ret

fmt_seh:   db "SEH: code=%x addr=%x", 10, 0
fmt_sehp:  db "SEH: nparams=%d faultaddr=%x", 10, 0
fmt_raise: db "SEH: raised code=%x", 10, 0
fmt_done:  db "SEH: resumed + raise done", 10, 0
