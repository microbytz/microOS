; ASMTEST.asm — NASM i386 console self-test for Gemini OS.
; Built by tools/build_posix.py: nasm -f win32 -> COFF obj -> ld -mi386pe
; -> objcopy ELF32, same link line as the C apps (crt0 + libc + setjmp).
; Symbols use the i386pe C convention: _name. main is cdecl.
;
; Covers: argc, u64 mul, iterative fib, gcd, unrolled sum, in-place string
; reverse, and a real file read through libc stdio (/APPS/ASMTEST.TXT).

BITS 32

global _main
extern _printf
extern _fopen
extern _fgets
extern _fclose
extern _puts

section .text

; int main(int argc, char** argv, char** envp)  (cdecl)
_main:
    push    ebp
    mov     ebp, esp
    push    ebx
    push    esi
    push    edi

    mov     eax, [ebp + 8]          ; argc
    push    eax
    push    fmt_argc
    call    _printf
    add     esp, 8

    ; ---- u64 multiply: (2^32-1)^2 = 0xFFFFFFFE00000001 ----
    ; gemlibc printf has no %ll — print the two 32-bit halves as %08x.
    mov     eax, 0xFFFFFFFF
    mov     edx, 0xFFFFFFFF
    mul     edx                     ; edx:eax = 64-bit product
    push    eax                     ; low half  (arg2)
    push    edx                     ; high half (arg1)
    push    fmt_u64
    call    _printf
    add     esp, 12

    ; ---- fib(20) iterative: esi=prev edi=cur ----
    xor     ecx, ecx                ; i = 0
    xor     esi, esi                ; a = 0
    mov     edi, 1                  ; b = 1
.fib_loop:
    cmp     ecx, 20
    jge     .fib_done
    mov     eax, esi
    add     esi, edi
    mov     edi, eax
    inc     ecx
    jmp     .fib_loop
.fib_done:
    push    esi                     ; fib(20) = 6765
    push    fmt_fib
    call    _printf
    add     esp, 8

    ; ---- gcd(1071, 462) = 21 (euclid) ----
    mov     esi, 1071
    mov     edi, 462
.gcd_loop:
    mov     eax, edi
    xor     edx, edx
    div     esi                     ; edx = edi % esi
    mov     edi, esi
    mov     esi, edx
    test    edx, edx
    jnz     .gcd_loop
    push    edi                     ; gcd
    push    fmt_gcd
    call    _printf
    add     esp, 8

    ; ---- sum 1..20 = 210 ----
    xor     eax, eax
    mov     ecx, 20
.sum_loop:
    add     eax, ecx
    dec     ecx
    jnz     .sum_loop
    push    eax
    push    fmt_sum
    call    _printf
    add     esp, 8

    ; ---- reverse "hello asm world" in place ----
    mov     esi, str_hello
    mov     edi, esi
.rev_len:
    cmp     byte [edi], 0
    je      .rev_last
    inc     edi
    jmp     .rev_len
.rev_last:
    dec     edi                     ; -> last char
.rev_swap:
    cmp     esi, edi
    jae     .rev_done
    mov     al, [esi]
    mov     bl, [edi]
    mov     [esi], bl
    mov     [edi], al
    inc     esi
    dec     edi
    jmp     .rev_swap
.rev_done:
    push    str_hello
    push    fmt_rev
    call    _printf
    add     esp, 8

    ; ---- file I/O: fgets from /APPS/ASMTEST.TXT ----
    push    mode_r
    push    path_txt
    call    _fopen
    add     esp, 8
    test    eax, eax
    jz      .file_fail
    mov     ebx, eax                ; save FILE*
    push    ebx                     ; fp   (arg3)
    push    127                     ; size (arg2)
    push    file_buf                ; buf  (arg1)
    call    _fgets
    add     esp, 12
    push    eax                     ; fgets result
    push    file_buf
    push    fmt_file
    call    _printf
    add     esp, 12
    push    ebx
    call    _fclose
    add     esp, 4
    push    str_done
    call    _puts
    jmp     .out
.file_fail:
    push    str_noent
    call    _puts
.out:
    xor     eax, eax                ; return 0
    pop     edi
    pop     esi
    pop     ebx
    mov     esp, ebp
    pop     ebp
    ret

section .rdata
fmt_argc:   db "ASM:argc=%d", 10, 0
fmt_u64:    db "ASM:u64=%08x%08x", 10, 0
fmt_fib:    db "ASM:fib(20)=%d", 10, 0
fmt_gcd:    db "ASM:gcd=%d", 10, 0
fmt_sum:    db "ASM:sum20=%d", 10, 0
fmt_rev:    db "ASM:rev=%s", 10, 0
fmt_file:   db "ASM:file=%s", 10, 0
path_txt:   db "/APPS/ASMTEST.TXT", 0
mode_r:     db "r", 0
str_hello:  db "hello asm world", 0
str_done:   db "ASM:DONE", 0
str_noent:  db "ASM:file:missing", 0

section .bss
file_buf:   resb 128
