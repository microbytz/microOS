; ERRTEST — stderr grafting test: child ERRECHO.EXE writes ERRMARK! to
; stderr and OUTMARK! to stdout; parent grafts two separate pipes through
; STARTF_USESTDHANDLES (hStdOutput + hStdError) and verifies the streams
; stay separated. Proves the SYS_SPAWN3 3-fd graft end-to-end.
BITS 32
org 0x401000

%define IAT(i)  [0x41414100 + (i)*4]
%define I_printf    0          ; msvcrt — cdecl
%define I_CreatePipe 1         ; kernel32 — stdcall 4
%define I_Create    2          ; CreateProcessA — stdcall 10
%define I_Wait      3          ; WaitForSingleObject — stdcall 2
%define I_Close     4          ; CloseHandle — stdcall 1
%define I_ReadFile  5          ; ReadFile — stdcall 5
%define I_Exit      6          ; ExitProcess — stdcall 1

; frame: si 68 @ebp+0, pi 16 @ebp+68,
;   r1 @84, w1 @88, r2 @92, w2 @96, nread @100, n1 @104, n2 @108
;   buf1 380 @ebp+112, buf2 380 @ebp+492
; NOTE: the stdout pipe also carries the child WINEBOX's own banner noise
; (~110 bytes before the payload), so reads must be large enough for the
; scan to reach past it — 90 bytes was the v1 bug (FALSE FAIL with n1=90).
entry:
        sub     esp, 880
        mov     ebp, esp
        xor     eax, eax
        mov     ecx, 220
        lea     edi, [ebp]
.z:     mov     [edi], eax
        add     edi, 4
        loop    .z

        ; CreatePipe(&r1, &w1, 0, 0) — stdout pipe
        push    0
        push    0
        lea     eax, [ebp+88]
        push    eax
        lea     eax, [ebp+84]
        push    eax
        call    IAT(I_CreatePipe)
        test    eax, eax
        jz      .cfail
        ; CreatePipe(&r2, &w2, 0, 0) — stderr pipe
        push    0
        push    0
        lea     eax, [ebp+96]
        push    eax
        lea     eax, [ebp+92]
        push    eax
        call    IAT(I_CreatePipe)
        test    eax, eax
        jz      .cfail

        ; STARTUPINFO: cb, flags=STARTF_USESTDHANDLES, out=w1, err=w2
        mov     dword [ebp], 68
        mov     dword [ebp+44], 0x100
        mov     eax, [ebp+88]
        mov     [ebp+60], eax                    ; hStdOutput = w1
        mov     eax, [ebp+96]
        mov     [ebp+64], eax                    ; hStdError = w2

        ; CreateProcessA(NULL, "ERRECHO.EXE", 0,0, TRUE, 0,0,0, &si, &pi)
        lea     eax, [ebp+68]
        push    eax
        lea     eax, [ebp]
        push    eax
        push    0
        push    0
        push    0
        push    1
        push    0
        push    0
        push    childname
        push    0
        call    IAT(I_Create)
        test    eax, eax
        jz      .cfail

        push    dword [ebp+88]
        call    IAT(I_Close)
        push    dword [ebp+96]
        call    IAT(I_Close)

        push    30000
        push    dword [ebp+68]
        call    IAT(I_Wait)

        ; ReadFile(r1, buf1, 90, &n, 0) -> n1
        push    0
        lea     eax, [ebp+100]
        push    eax
        push    370
        lea     eax, [ebp+112]
        push    eax
        push    dword [ebp+84]
        call    IAT(I_ReadFile)
        mov     eax, [ebp+100]
        mov     [ebp+104], eax
        ; ReadFile(r2, buf2, 90, &n, 0) -> n2
        mov     dword [ebp+100], 0
        push    0
        lea     eax, [ebp+100]
        push    eax
        push    370
        lea     eax, [ebp+212]
        push    eax
        push    dword [ebp+92]
        call    IAT(I_ReadFile)
        mov     eax, [ebp+100]
        mov     [ebp+108], eax

        ; buf1 must contain 'OUTM' (0x4D54554F) and not 'ERRM' (0x4D525245)
        mov     ecx, [ebp+104]
        lea     esi, [ebp+112]
        call    scan_outm
        test    edx, edx
        jz      .fail
        mov     ecx, [ebp+104]
        lea     esi, [ebp+112]
        call    scan_errm
        test    edx, edx
        jnz     .fail
        ; buf2 must contain 'ERRM'
        mov     ecx, [ebp+108]
        lea     esi, [ebp+212]
        call    scan_errm
        test    edx, edx
        jz      .fail
        push    dword [ebp+108]
        push    dword [ebp+104]
        push    fmt_pass
        call    IAT(I_printf)
        add     esp, 12
        push    0
        call    IAT(I_Exit)
.fail:
        push    dword [ebp+108]
        push    dword [ebp+104]
        push    fmt_fail
        call    IAT(I_printf)
        add     esp, 12
        push    1
        call    IAT(I_Exit)
.cfail:
        push    fmt_cfail
        call    IAT(I_printf)
        add     esp, 4
        push    1
        call    IAT(I_Exit)

; scan_errm / scan_outm: ecx=len, esi=buf -> edx=1 if found else 0
scan_errm:
        xor     edx, edx
.l:     cmp     ecx, 4
        jb      .done
        cmp     dword [esi], 0x4D525245          ; 'ERRM' little-endian
        je      .hit
        inc     esi
        dec     ecx
        jmp     .l
.hit:   mov     edx, 1
.done:  ret
scan_outm:
        xor     edx, edx
.l:     cmp     ecx, 4
        jb      .done
        cmp     dword [esi], 0x4D54554F          ; 'OUTM' little-endian
        je      .hit
        inc     esi
        dec     ecx
        jmp     .l
.hit:   mov     edx, 1
.done:  ret

childname: db 'ERRECHO.EXE',0
fmt_pass:  db 'ERRTEST: PASS n1=%u n2=%u',10,0
fmt_fail:  db 'ERRTEST: FAIL n1=%u n2=%u',10,0
fmt_cfail: db 'ERRTEST: CFAIL',10,0
