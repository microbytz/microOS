; ASMGFX.asm — NASM i386 GUI demo for Gemini OS via raw int 0x80 gemkit.
; Same syscall surface as posix/gemkit.h: eax=nr, args ebx,ecx,edx,esi,edi.
; Prints asmgfx:* markers to serial via libc printf.

BITS 32

global _main
extern _printf

%define SYS_TICKS        0
%define SYS_FILL_RECT    3
%define SYS_DRAW_STRING  4
%define SYS_SET_PIXEL    5
%define SYS_WIN_CREATE   6
%define SYS_SLEEP        11
%define SYS_POLL         16
%define SYS_BEEP         81

; colors are 0x00BBGGRR like gemkit users
%define C_RED     0x000000FF
%define C_GREEN   0x0000FF00
%define C_BLUE    0x00FF0000
%define C_WHITE   0x00FFFFFF
%define C_YELLOW  0x0000FFFF

section .text

; int main(int argc, char** argv, char** envp)  (cdecl)
_main:
    push    ebp
    mov     ebp, esp
    push    ebx
    push    esi
    push    edi

    push    msg_start
    call    _printf
    add     esp, 4

    ; ---- win_create(0,0,360,240,"ASM GFX") ----
    mov     eax, SYS_WIN_CREATE
    xor     ebx, ebx                ; x
    xor     ecx, ecx                ; y
    mov     edx, (360 << 16) | 240  ; w<<16 | h
    push    title
    pop     esi                     ; title ptr
    xor     edi, edi
    int     0x80
    mov     [win], eax
    test    eax, eax
    jz      .fail
    push    msg_win
    call    _printf
    add     esp, 4

    ; ---- fill_rect(win, 0,0,360,240, blue) ----
    mov     eax, SYS_FILL_RECT
    mov     ebx, [win]
    xor     ecx, ecx
    xor     edx, edx
    mov     esi, (360 << 16) | 240
    mov     edi, C_BLUE
    int     0x80

    ; ---- draw_string(win, 20,20,"raw int 0x80 gemkit", white) ----
    mov     eax, SYS_DRAW_STRING
    mov     ebx, [win]
    mov     ecx, 20
    mov     edx, 20
    push    str_title
    pop     esi
    mov     edi, C_WHITE
    int     0x80

    ; ---- red stripe at y=60 ----
    mov     eax, SYS_FILL_RECT
    mov     ebx, [win]
    mov     ecx, 20
    mov     edx, 60
    mov     esi, (200 << 16) | 40
    mov     edi, C_RED
    int     0x80

    ; ---- green stripe at y=120 ----
    mov     eax, SYS_FILL_RECT
    mov     ebx, [win]
    mov     ecx, 20
    mov     edx, 120
    mov     esi, (200 << 16) | 40
    mov     edi, C_GREEN
    int     0x80
    push    msg_rects
    call    _printf
    add     esp, 4

    ; ---- 32 yellow pixels on a diagonal: x=i*8, y=i*6 ----
    mov     dword [px_i], 0
.px_loop:
    mov     edi, [px_i]
    cmp     edi, 32
    jge     .px_done
    mov     eax, SYS_SET_PIXEL
    mov     ebx, [win]
    mov     ecx, edi
    imul    ecx, edi, 8             ; x = i*8
    mov     edx, edi
    imul    edx, edi, 6             ; y = i*6
    xor     esi, esi                ; arg4 = 0
    mov     edi, C_YELLOW           ; arg5 = color (edi reusable: px_i in mem)
    int     0x80
    inc     dword [px_i]
    jmp     .px_loop
.px_done:
    push    msg_pixels
    call    _printf
    add     esp, 4

    ; ---- beep 880Hz ~110ms then stop ----
    mov     eax, SYS_BEEP
    mov     ebx, 880
    int     0x80
    mov     eax, SYS_SLEEP
    mov     ebx, 2                  ; ~2 ticks at 18.2Hz
    int     0x80
    xor     ebx, ebx
    mov     eax, SYS_BEEP
    int     0x80
    push    msg_beep
    call    _printf
    add     esp, 4

    ; ---- poll events: key/click or ~200 ticks timeout ----
    xor     edi, edi
.poll_loop:
    cmp     edi, 200
    jge     .poll_done
    mov     eax, SYS_POLL
    mov     ebx, [win]
    push    ev
    pop     ecx
    int     0x80
    test    eax, eax
    jle     .poll_none
    cmp     dword [ev], 0           ; GK_EVT_NONE
    je      .poll_none
    push    msg_key
    call    _printf
    add     esp, 4
    jmp     .poll_done
.poll_none:
    mov     eax, SYS_SLEEP
    mov     ebx, 1
    int     0x80
    inc     edi
    jmp     .poll_loop
.poll_done:

    push    msg_done
    call    _printf
    add     esp, 4

    xor     eax, eax
    jmp     .out
.fail:
    push    msg_fail
    call    _printf
    add     esp, 4
    mov     eax, -1
.out:
    pop     edi
    pop     esi
    pop     ebx
    mov     esp, ebp
    pop     ebp
    ret

section .rdata
title:      db "ASM GFX", 0
str_title:  db "raw int 0x80 gemkit", 0
msg_start:  db "asmgfx: starting", 10, 0
msg_win:    db "asmgfx: window created", 10, 0
msg_rects:  db "asmgfx: rects drawn", 10, 0
msg_pixels: db "asmgfx: pixels drawn", 10, 0
msg_beep:   db "asmgfx: beep done", 10, 0
msg_key:    db "asmgfx: key event", 10, 0
msg_done:   db "asmgfx: done", 10, 0
msg_fail:   db "asmgfx: win_create failed", 10, 0

section .data
win:        dd 0
px_i:       dd 0

section .bss
ev:         resd 4                 ; gk_event_t {type,d0,d1,d2}
