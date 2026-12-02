; PIETEST — CreatePipe + CreateProcess std-handle inheritance test.
; Child CRTEST.EXE writes "CRTEST: PASS" to its stdout, which is grafted
; onto the pipe write end via STARTF_USESTDHANDLES. Parent waits, reads
; the pipe, scans for "CRTEST".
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

; frame layout (ebp-relative):
;   si STARTUPINFO 68B @ebp+0 .. ebp+67
;   pi PROCESS_INFORMATION 16B @ebp+68 .. ebp+83
;   pipeR @ebp+84, pipeW @ebp+88, nread @ebp+92
;   buf 220B @ebp+96
entry:
        sub     esp, 320
        mov     ebp, esp
        xor     eax, eax
        mov     ecx, 78
        lea     edi, [ebp]
.z:     mov     [edi], eax
        add     edi, 4
        loop    .z

        ; CreatePipe(&r, &w, 0, 0)
        push    0
        push    0
        lea     eax, [ebp+88]
        push    eax
        lea     eax, [ebp+84]
        push    eax
        call    IAT(I_CreatePipe)
        test    eax, eax
        jz      .cfail

        ; STARTUPINFO: cb=68, dwFlags@44=STARTF_USESTDHANDLES(0x100),
        ; hStdInput@56=0, hStdOutput@60=pipeW, hStdError@64=pipeW
        mov     dword [ebp], 68
        mov     dword [ebp+44], 0x100
        mov     eax, [ebp+88]
        mov     [ebp+60], eax
        mov     [ebp+64], eax

        ; CreateProcessA(NULL, "CRTEST.EXE", 0,0, TRUE, 0,0,0, &si, &pi)
        lea     eax, [ebp+68]
        push    eax
        lea     eax, [ebp]
        push    eax
        push    0
        push    0
        push    0
        push    1                            ; bInheritHandles = TRUE
        push    0
        push    0
        push    childname
        push    0
        call    IAT(I_Create)
        test    eax, eax
        jz      .cfail

        ; close parent copy of the write end so reads see EOF
        push    dword [ebp+88]
        call    IAT(I_Close)

        ; wait for child, then drain the pipe
        push    30000
        push    dword [ebp+68]
        call    IAT(I_Wait)
        push    0
        lea     eax, [ebp+92]
        push    eax
        push    200
        lea     eax, [ebp+96]
        push    eax
        push    dword [ebp+84]
        call    IAT(I_ReadFile)
        ; scan buf[0..nread) for "CRTEST": bytes 'CRTE' = dword 0x45545243,
        ; 'ST' = word 0x5453 (little-endian)
        mov     ecx, [ebp+92]
        lea     esi, [ebp+96]
.scan:
        cmp     ecx, 6
        jb      .fail
        cmp     dword [esi], 0x45545243
        jne     .next
        cmp     word [esi+4], 0x5453
        je      .pass
.next:
        inc     esi
        dec     ecx
        jmp     .scan
.pass:
        push    dword [ebp+92]
        push    fmt_pass
        call    IAT(I_printf)
        add     esp, 8
        push    0
        call    IAT(I_Exit)
.fail:
        push    dword [ebp+92]
        push    fmt_fail
        call    IAT(I_printf)
        add     esp, 8
        push    1
        call    IAT(I_Exit)
.cfail:
        push    fmt_cfail
        call    IAT(I_printf)
        add     esp, 4
        push    1
        call    IAT(I_Exit)

childname: db 'CRTEST.EXE',0
fmt_pass:  db 'PIETEST: PASS read=%u',10,0
fmt_fail:  db 'PIETEST: FAIL read=%u',10,0
fmt_cfail: db 'PIETEST: CFAIL',10,0
