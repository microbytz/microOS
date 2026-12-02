; REGTEST1 — writes HKCU\software\gtest\magic="hive42", exits.
; Persistence is proven by REGTEST2 reading it in a LATER winebox process.
BITS 32
org 0x401000

%define IAT(i)  [0x41414100 + (i)*4]
%define I_printf    0          ; msvcrt — cdecl
%define I_CreateKey 1          ; advapi32 RegCreateKeyExA — stdcall 9
%define I_SetVal    2          ; advapi32 RegSetValueExA — stdcall 6
%define I_CloseKey  3          ; advapi32 RegCloseKey — stdcall 1
%define I_Exit      4          ; kernel32 ExitProcess — stdcall 1

%define HKCU 0x80000001

; frame: hk @ebp, rc1 @ebp+4, rc2 @ebp+8
entry:
        sub     esp, 16
        mov     ebp, esp
        ; RegCreateKeyExA(HKCU, "software\gtest", 0, 0, 0, 0, 0, &hk, 0)
        push    0
        lea     eax, [ebp]
        push    eax
        push    0
        push    0
        push    0
        push    0
        push    0
        push    subkey
        push    HKCU
        call    IAT(I_CreateKey)
        mov     [ebp+4], eax
        test    eax, eax
        jnz     .fail
        ; RegSetValueExA(hk, "magic", 0, 1(REG_SZ), "hive42", 7)
        push    7
        push    magicval
        push    1
        push    0
        push    valuename
        push    dword [ebp]
        call    IAT(I_SetVal)
        mov     [ebp+8], eax
        push    dword [ebp]
        call    IAT(I_CloseKey)
        mov     eax, [ebp+8]
        test    eax, eax
        jnz     .fail
        push    fmt_ok
        call    IAT(I_printf)
        add     esp, 4
        push    0
        call    IAT(I_Exit)
.fail:
        push    dword [ebp+4]
        push    dword [ebp+8]
        push    fmt_fail
        call    IAT(I_printf)
        add     esp, 12
        push    1
        call    IAT(I_Exit)

subkey:    db 'software\gtest',0
valuename: db 'magic',0
magicval:  db 'hive42',0
fmt_ok:    db 'REGTEST1: wrote hive value',10,0
fmt_fail:  db 'REGTEST1: FAIL ck=%u sv=%u',10,0
