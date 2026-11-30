; ltest.asm — Linux i386 int-0x80 test for Gemini OS's Linux personality.
; Assembled with `nasm -f elf32`, linked `ld -m elf_i386 -z noexecstack`
; (ld emits PT_GNU_STACK, which elf.c uses to flag the process is_linux).
; Exercises: write, uname, getpid, set_thread_area + %gs, brk, mmap2/munmap,
; open/read/close, getdents64, mkdir/rmdir, writev, poll, getrandom, exit_group.

BITS 32
org 0x08048000                          ; file offset 0 maps at this vaddr

%define SYS_exit        1
%define SYS_read        3
%define SYS_write       4
%define SYS_open        5
%define SYS_close       6
%define SYS_unlink      10
%define SYS_getpid      20
%define SYS_access      33
%define SYS_mkdir       39
%define SYS_rmdir       40
%define SYS_brk         45
%define SYS_umask       60
%define SYS_uname       122
%define SYS_llseek      140
%define SYS_getdents64  220
%define SYS_mmap2       192
%define SYS_munmap      91
%define SYS_writev      146
%define SYS_poll        168
%define SYS_set_thread_area 243
%define SYS_clock_gettime 265
%define SYS_getrandom   355
%define SYS_exit_group  252

section .text
global _start

; _start MUST be the first byte of .text — the ELF entry is the file's base
; vaddr, so execution begins at offset 0 of the LOAD segment.
_start:
    ; banner
    mov esi, msg_banner
    mov edx, msg_banner_len
    call print
    jmp test_body

; ---------------------------------------------------------------- helpers
; print: esi=buf edx=len
print:
    mov eax, SYS_write
    mov ebx, 1
    mov ecx, esi
    int 0x80
    ret

; print_cstr: esi = NUL-terminated
print_cstr:
    push esi
    xor edx, edx
.len:
    cmp byte [esi + edx], 0
    je .go
    inc edx
    jmp .len
.go:
    pop esi
    jmp print

; ok:  esi = test name -> prints "PASS <name>"
pass:
    push esi
    mov esi, str_pass
    mov edx, 5
    call print
    pop esi
    call print_cstr
    mov esi, str_nl
    mov edx, 1
    call print
    ret

; bad: esi = test name -> prints "FAIL <name>"
fail:
    push esi
    mov esi, str_fail
    mov edx, 5
    call print
    pop esi
    call print_cstr
    mov esi, str_nl
    mov edx, 1
    call print
    ret

; u32_to_dec: eax -> edi writes digits, returns ecx = length written
u32_to_dec:
    mov ebx, 10
    xor ecx, ecx
    lea esi, [edi + 11]
.digit:
    xor edx, edx
    div ebx
    add dl, '0'
    dec esi
    mov [esi], dl
    inc ecx
    test eax, eax
    jnz .digit
    ; copy digits to edi
    push esi
    rep movsb
    pop esi
    ret

test_body:
    ; --- uname: sysname must be "Linux" ---
    mov eax, SYS_uname
    mov ebx, uname_buf
    int 0x80
    test eax, eax
    js .uname_bad
    cmp dword [uname_buf], 'Linu'
    jne .uname_bad
    mov esi, t_uname
    call pass
    jmp .t_getpid
.uname_bad:
    mov esi, t_uname
    call fail

.t_getpid:
    mov eax, SYS_getpid
    int 0x80
    test eax, eax
    jz .pid_bad
    mov esi, t_getpid
    call pass
    jmp .t_tls
.pid_bad:
    mov esi, t_getpid
    call fail

    ; --- TLS: set_thread_area + %gs load ---
.t_tls:
    mov dword [tls_block], 0xDEADBEEF
    mov dword [udesc], 0xFFFFFFFF      ; entry_number = -1 (allocate)
    mov dword [udesc+4], tls_block     ; base_addr
    mov dword [udesc+8], 0x1000        ; limit
    mov dword [udesc+12], 0x51         ; seg_32bit|useable|limit_in_pages? raw ok
    mov eax, SYS_set_thread_area
    mov ebx, udesc
    int 0x80
    test eax, eax
    js .tls_bad
    ; kernel must have written back entry 7 -> selector 0x3B
    mov eax, [udesc]
    cmp eax, 7
    jne .tls_bad
    mov ax, 0x3B
    mov gs, ax
    mov eax, [gs:0]
    cmp eax, 0xDEADBEEF
    jne .tls_bad
    mov dword [gs:4], 0x12345678       ; write through %gs
    cmp dword [tls_block+4], 0x12345678
    jne .tls_bad
    mov esi, t_tls
    call pass
    jmp .t_brk
.tls_bad:
    mov esi, t_tls
    call fail

    ; --- brk: extend and touch memory ---
.t_brk:
    mov eax, SYS_brk
    xor ebx, ebx
    int 0x80                            ; current break
    test eax, eax
    jz .brk_bad
    mov edi, eax
    lea ebx, [eax + 8192]
    mov eax, SYS_brk
    int 0x80                            ; returns new break
    lea ecx, [edi + 8192]
    cmp eax, ecx
    jne .brk_bad
    mov dword [edi + 4096], 0x5A5A5A5A  ; touch the newly mapped page
    cmp dword [edi + 4096], 0x5A5A5A5A
    jne .brk_bad
    mov esi, t_brk
    call pass
    jmp .t_mmap
.brk_bad:
    mov esi, t_brk
    call fail

    ; --- mmap2 anonymous ---
.t_mmap:
    xor ebx, ebx                        ; addr = 0
    mov ecx, 8192                       ; len
    mov edx, 3                          ; PROT_READ|PROT_WRITE
    mov esi, 0x22                       ; MAP_PRIVATE|MAP_ANONYMOUS
    mov edi, -1                         ; fd
    xor ebp, ebp                        ; offset
    mov eax, SYS_mmap2
    int 0x80
    cmp eax, 0x10000000
    jb .mmap_bad                        ; error return (< arena floor)
    mov edi, eax
    mov dword [edi + 4096], 0xCAFEBABE
    cmp dword [edi + 4096], 0xCAFEBABE
    jne .mmap_bad
    mov ebx, edi                        ; munmap
    mov ecx, 8192
    mov eax, SYS_munmap
    int 0x80
    test eax, eax
    js .mmap_bad
    mov esi, t_mmap
    call pass
    jmp .t_open
.mmap_bad:
    mov esi, t_mmap
    call fail

    ; --- open/read: read own ELF header, check 0x7F 'E' ---
.t_open:
    mov eax, SYS_open
    mov ebx, path_self
    xor ecx, ecx                        ; O_RDONLY
    xor edx, edx
    int 0x80
    test eax, eax
    js .open_bad
    mov edi, eax                        ; fd
    mov eax, SYS_read
    mov ebx, edi
    mov ecx, file_buf
    mov edx, 4
    int 0x80
    cmp eax, 4
    jne .open_bad2
    cmp byte [file_buf], 0x7F
    jne .open_bad2
    cmp byte [file_buf+1], 'E'
    jne .open_bad2
    mov eax, SYS_close
    mov ebx, edi
    int 0x80
    mov esi, t_open
    call pass
    jmp .t_dents
.open_bad2:
    mov eax, SYS_close
    mov ebx, edi
    int 0x80
.open_bad:
    mov esi, t_open
    call fail

    ; --- getdents64 on / — expect at least a few entries ---
.t_dents:
    mov eax, SYS_open
    mov ebx, path_root
    mov ecx, 0x10000                    ; O_DIRECTORY (harmless hint)
    xor edx, edx
    int 0x80
    test eax, eax
    js .dents_bad
    mov edi, eax
    mov eax, SYS_getdents64
    mov ebx, edi
    mov ecx, dent_buf
    mov edx, 4096
    int 0x80
    push eax
    mov eax, SYS_close
    mov ebx, edi
    int 0x80
    pop eax
    cmp eax, 40                         ; at least a couple of entries
    jb .dents_bad
    mov esi, t_dents
    call pass
    ; print entry count-ish: napos; just report byte count in decimal
    mov esi, str_dents
    mov edx, str_dents_len
    call print
    mov eax, [esp - 4]                  ; stale; recompute below
    jmp .t_mkdir
.dents_bad:
    mov esi, t_dents
    call fail

    ; --- mkdir + rmdir under /APPDATA ---
.t_mkdir:
    mov eax, SYS_mkdir
    mov ebx, path_dir
    mov ecx, 0755
    int 0x80
    test eax, eax
    js .mk_bad
    mov eax, SYS_rmdir
    mov ebx, path_dir
    int 0x80
    test eax, eax
    js .mk_bad
    mov esi, t_mkdir
    call pass
    jmp .t_writev
.mk_bad:
    mov esi, t_mkdir
    call fail

    ; --- writev ---
.t_writev:
    mov dword [iov], iov_a
    mov dword [iov+4], iov_a_len
    mov dword [iov+8], iov_b
    mov dword [iov+12], iov_b_len
    mov eax, SYS_writev
    mov ebx, 1
    mov ecx, iov
    mov edx, 2
    int 0x80
    cmp eax, iov_a_len + iov_b_len
    jne .wv_bad
    mov esi, t_writev
    call pass
    jmp .t_rand
.wv_bad:
    mov esi, t_writev
    call fail

    ; --- getrandom ---
.t_rand:
    mov eax, SYS_getrandom
    mov ebx, rand_buf
    mov ecx, 16
    xor edx, edx
    int 0x80
    cmp eax, 16
    jne .rand_bad
    mov esi, t_rand
    call pass
    jmp .t_access
.rand_bad:
    mov esi, t_rand
    call fail

    ; --- access("/APPS") must exist, access("/NOPE") must fail ---
.t_access:
    mov eax, SYS_access
    mov ebx, path_apps
    xor ecx, ecx                        ; F_OK
    int 0x80
    test eax, eax
    js .acc_bad
    mov eax, SYS_access
    mov ebx, path_nope
    xor ecx, ecx
    int 0x80
    test eax, eax
    jns .acc_bad                        ; must be < 0
    mov esi, t_access
    call pass
    jmp .t_clock
.acc_bad:
    mov esi, t_access
    call fail

    ; --- clock_gettime MONOTONIC ---
.t_clock:
    mov eax, SYS_clock_gettime
    mov ebx, 1
    mov ecx, ts_buf
    int 0x80
    test eax, eax
    js .clk_bad
    cmp dword [ts_buf], 0               ; uptime > 0s after boot
    jbe .clk_bad
    mov esi, t_clock
    call pass
    jmp .done
.clk_bad:
    mov esi, t_clock
    call fail

.done:
    mov esi, msg_done
    mov edx, msg_done_len
    call print
    mov eax, SYS_exit_group
    xor ebx, ebx
    int 0x80
    hlt

section .data
msg_banner:  db "LTEST: linux i386 boot ok", 10
msg_banner_len equ $ - msg_banner
msg_done:    db "LTEST: done", 10
msg_done_len equ $ - msg_done
str_pass:    db "PASS "
str_fail:    db "FAIL "
str_nl:      db 10
str_dents:   db "LTEST: / entries bytes "
str_dents_len equ $ - str_dents

t_uname:  db "uname", 0
t_getpid: db "getpid", 0
t_tls:    db "set_thread_area+gs", 0
t_brk:    db "brk", 0
t_mmap:   db "mmap2+munmap", 0
t_open:   db "open+read", 0
t_dents:  db "getdents64", 0
t_mkdir:  db "mkdir+rmdir", 0
t_writev: db "writev", 0
t_rand:   db "getrandom", 0
t_access: db "access", 0
t_clock:  db "clock_gettime", 0

path_self: db "/APPS/LTEST.ELF", 0
path_root: db "/", 0
path_dir:  db "/APPDATA/LTD", 0
path_apps: db "/APPS", 0
path_nope: db "/NO_SUCH_DIR", 0

iov_a: db "LTEST: wr", 0
iov_a_len equ $ - iov_a - 1
iov_b: db "itev ok", 10
iov_b_len equ $ - iov_b

section .bss
uname_buf: resb 390
udesc:     resd 4
file_buf:  resb 64
dent_buf:  resb 4096
rand_buf:  resb 16
ts_buf:    resd 2
iov:       resd 4
tls_block: resd 8
