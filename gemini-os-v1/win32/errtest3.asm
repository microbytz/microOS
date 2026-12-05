; ERRTEST v3 — stderr grafting test with position diagnostics.
; child ERRECHO.EXE writes ERRMARK! to stderr and OUTMARK! to stdout;
; parent grafts two separate pipes through STARTF_USESTDHANDLES and
; verifies stream separation (SYS_SPAWN3 3-fd graft end-to-end).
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
;   positions o1 @120, e1 @124, e2 @128
;   buf1 380 @ebp+132, buf2 380 @ebp+512
; NOTE: the stdout pipe also carries the child WINEBOX's own banner noise
; (~110 bytes before the payload) — reads must reach past it.
entry:
        sub     esp, 900
        mov     ebp, esp
        xor     eax, eax
        mov     ecx, 225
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

        ; ReadFile(r1, buf1, 370, &n, 0) -> n1
        push    0
        lea     eax, [ebp+100]
        push    eax
        push    370
        lea     eax, [ebp+132]
        push    eax
        push    dword [ebp+84]
        call    IAT(I_ReadFile)
        mov     eax, [ebp+100]
        mov     [ebp+104], eax
        ; ReadFile(r2, buf2, 370, &n, 0) -> n2
        mov     dword [ebp+100], 0
        push    0
        lea     eax, [ebp+100]
        push    eax
        push    370
        lea     eax, [ebp+512]
        push    eax
        push    dword [ebp+92]
        call    IAT(I_ReadFile)
        mov     eax, [ebp+100]
        mov     [ebp+108], eax

        ; position diagnostics: o1 = OUTM pos in buf1, e1 = ERRM pos in
        ; buf1, e2 = ERRM pos in buf2 (all position+1, 0 = absent)
        mov     ecx, [ebp+104]
        lea     esi, [ebp+132]
        mov     edi, 0x4D54554F                  ; 'OUTM'
        call    scanpos
        mov     [ebp+120], edx
        mov     ecx, [ebp+104]
        lea     esi, [ebp+132]
        mov     edi, 0x4D525245                  ; 'ERRM'
        call    scanpos
        mov     [ebp+124], edx
        mov     ecx, [ebp+108]
        lea     esi, [ebp+512]
        mov     edi, 0x4D525245
        call    scanpos
        mov     [ebp+128], edx
        push    dword [ebp+104]
        push    dword [ebp+128]
        push    dword [ebp+124]
        push    dword [ebp+120]
        push    fmt_diag
        call    IAT(I_printf)
        add     esp, 20

        ; verdict: OUTM in buf1, no ERRM in buf1, ERRM in buf2
        cmp     dword [ebp+120], 0
        je      .fail
        cmp     dword [ebp+124], 0
        jne     .fail
        cmp     dword [ebp+128], 0
        je      .fail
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
.cfail:
        push    fmt_cfail
        call    IAT(I_printf)
        add     esp, 4
        push    1
        call    IAT(I_Exit)

; scanpos: ecx=len, esi=buf, edi=needle -> edx = hit position+1, 0 if absent
scanpos:
        push    esi
        xor     edx, edx
.l:     cmp     ecx, 4
        jb      .miss
        cmp     dword [esi], edi
        je      .hit
        inc     esi
        dec     ecx
        jmp     .l
.hit:   mov     edx, esi
        pop     esi
        sub     edx, esi
        inc     edx                              ; position+1
        ret
.miss:  pop     esi
        xor     edx, edx
        ret

childname: db 'ERRECHO.EXE',0
fmt_diag:  db 'ERRTEST: o1=%u e1=%u e2=%u n1=%u',10,0
fmt_pass:  db 'ERRTEST: PASS',10,0
fmt_fail:  db 'ERRTEST: FAIL',10,0
fmt_cfail: db 'ERRTEST: CFAIL',10,0
