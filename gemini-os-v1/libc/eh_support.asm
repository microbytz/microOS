; Exception-unwinding helpers — ctx capture + landing jump (i386).
section .text
global _unwind_capture
global _unwind_jump

; void unwind_capture(uint32_t ctx[10])
; ctx[0..8] = eax ecx edx ebx esp ebp esi edi eip
; Records the register file as of the CALLER of this function's caller
; frame — i.e. "as if executing at the call site inside the caller".
_unwind_capture:
    mov eax, [esp+4]        ; ctx
    mov [eax+12], ebx
    mov [eax+20], ebp
    mov [eax+24], esi
    mov [eax+28], edi
    mov ecx, [esp]          ; return address (eip at call site in caller)
    mov [eax+32], ecx
    lea ecx, [esp+8]        ; caller esp (past ret addr + arg)
    mov [eax+16], ecx
    mov ecx, eax            ; keep ctx; eax will be overwritten anyway
    mov dword [eax+0], 0    ; eax scratch (call-clobbered anyway)
    mov dword [eax+4], 0
    mov dword [eax+8], 0
    ret

; void unwind_jump(uint32_t ctx[10])
; Installs ALL registers from ctx and jumps to ctx->eip (the landing pad).
; Landing-pad convention on i386: eax = _Unwind_Exception*, edx = selector.
; NOTE: must not push anything onto the TARGET stack — esp becomes the
; frame's CFA and [cfa-4] is the caller return slot (corrupting it breaks
; the resume path).  Jump via an absolute memory target instead.
_unwind_jump:
    mov eax, [esp+4]
    mov ecx, [eax+32]       ; landing eip
    mov [_eh_jump_target], ecx
    mov ecx, [eax+4]
    mov ebx, [eax+12]
    mov esi, [eax+24]
    mov edi, [eax+28]
    mov ebp, [eax+20]
    mov edx, [eax+8]
    mov esp, [eax+16]       ; switch to target frame's stack — no writes
    mov eax, [eax]          ; eax = exception object for the landing pad
    jmp dword [_eh_jump_target]

section .data
global _eh_jump_target
_eh_jump_target: dd 0
