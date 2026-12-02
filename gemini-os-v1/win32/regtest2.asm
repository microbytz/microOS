; REGTEST2 — reads HKCU\software\gtest\magic in a fresh winebox process.
; PASS proves the hive round-tripped through /APPDATA/WINREG.BIN.
BITS 32
org 0x401000

%define IAT(i)  [0x41414100 + (i)*4]
%define I_printf    0          ; msvcrt — cdecl
%define I_OpenKey   1          ; advapi32 RegOpenKeyExA — stdcall 5
%define I_QueryVal  2          ; advapi32 RegQueryValueExA — stdcall 6
%define I_CloseKey  3          ; advapi32 RegCloseKey — stdcall 1
%define I_Exit      4          ; kernel32 ExitProcess — stdcall 1

%define HKCU 0x80000001

; frame: hk @ebp, rc @ebp+4, len @ebp+8, buf 32 @ebp+12
entry:
        sub     esp, 48
        mov     ebp, esp
        mov     dword [ebp+8], 32
        ; RegOpenKeyExA(HKCU, "software\gtest", 0, 0, &hk)
        lea     eax, [ebp]
        push    eax
        push    0
        push    0
        push    subkey
        push    HKCU
        call    IAT(I_OpenKey)
        mov     [ebp+4], eax
        test    eax, eax
        jnz     .fail
        ; RegQueryValueExA(hk, "magic", 0, 0, buf, &len)
        lea     eax, [ebp+8]
        push    eax
        lea     eax, [ebp+12]
        push    eax
        push    0
        push    0
        push    valuename
        push    dword [ebp]
        call    IAT(I_QueryVal)
        mov     ebx, eax
        push    dword [ebp]
        call    IAT(I_CloseKey)
        test    ebx, ebx
        jnz     .fail
        ; buf must be exactly "hive42"
        lea     esi, [ebp+12]
        mov     edi, magicval
.cmp:
        mov     al, [esi]
        cmp     al, [edi]
        jne     .failv
        test    al, al
        jz      .pass
        inc     esi
        inc     edi
        jmp     .cmp
.pass:
        push    fmt_pass
        call    IAT(I_printf)
        add     esp, 4
        push    0
        call    IAT(I_Exit)
.failv:
.fail:
        lea     eax, [ebp+12]
        push    eax
        push    dword [ebp+4]
        push    fmt_fail
        call    IAT(I_printf)
        add     esp, 12
        push    1
        call    IAT(I_Exit)

subkey:    db 'software\gtest',0
valuename: db 'magic',0
magicval:  db 'hive42',0
fmt_pass:  db 'REGTEST: PASS',10,0
fmt_fail:  db 'REGTEST: FAIL rc=%u val=%s',10,0
