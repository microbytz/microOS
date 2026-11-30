; DLLTEST — real-DLL import test.
; Imports gem_hello/gem_ver/gem_mul/gem_add from GEMDLL.DLL (a real PE32 DLL
; file on disk, loaded by winebox's module loader) plus builtin printf and
; ExitProcess. Prints "DLLTEST: add=5 mul=20 ver=42 msg=gemdll says hi".
BITS 32
org 0x401000

%define IAT(i)  [0x41414100 + (i)*4]
; flattened import order (must match mk_dlltest.py):
%define I_gem_hello   0       ; gemdll.dll — stdcall char*()
%define I_gem_ver     1       ; gemdll.dll — stdcall int()
%define I_gem_mul     2       ; gemdll.dll — stdcall int(int,int)
%define I_gem_add     3       ; gemdll.dll — stdcall int(int,int)
%define I_printf      4       ; msvcrt — cdecl
%define I_ExitProcess 5       ; kernel32 — stdcall

entry:
        call    IAT(I_gem_hello)        ; -> char* msg (relocated VA)
        push    eax                     ; vararg #4 = msg
        call    IAT(I_gem_ver)          ; -> 42
        push    eax                     ; vararg #3 = ver
        push    dword 5
        push    dword 4
        call    IAT(I_gem_mul)          ; -> 20 (stdcall, callee cleans)
        push    eax                     ; vararg #2 = mul
        push    dword 3
        push    dword 2
        call    IAT(I_gem_add)          ; -> 5
        push    eax                     ; vararg #1 = add
        push    dword fmt
        call    IAT(I_printf)           ; cdecl — caller cleans
        add     esp, 24
        push    dword 0
        call    IAT(I_ExitProcess)

fmt:    db "DLLTEST: add=%d mul=%d ver=%d msg=%s", 10, 0
