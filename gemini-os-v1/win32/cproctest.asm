; CPTEST — CreateProcessA/W wait+exitcode test.
; Spawns "CRTEST.EXE" (its own "CRTEST: PASS" prints via the shared console),
; then WaitForSingleObject + GetExitCodeProcess + CloseHandle.
; Prints "CPTEST: PASS" or "CPTEST: FAIL/CFAIL".
BITS 32
org 0x401000

%define IAT(i)  [0x41414100 + (i)*4]
; flattened import order (must match mk_cproctest.py):
%define I_printf    0          ; msvcrt — cdecl
%define I_Create    1          ; kernel32 CreateProcessA — stdcall 10
%define I_Wait      2          ; WaitForSingleObject — stdcall 2
%define I_GetExit   3          ; GetExitCodeProcess — stdcall 2
%define I_Close     4          ; CloseHandle — stdcall 1
%define I_GetLast   5          ; GetLastError — stdcall 0
%define I_Exit      6          ; ExitProcess — stdcall 1

; frame: si STARTUPINFO 68B @ebp+0, pi 16B @ebp+68, exit code @ebp+84
entry:
        sub     esp, 96
        mov     ebp, esp
        xor     eax, eax
        mov     ecx, 22
        lea     edi, [ebp]
.z:     mov     [edi], eax
        add     edi, 4
        loop    .z
        mov     dword [ebp], 68             ; si.cb

        ; CreateProcessA(NULL, "CRTEST.EXE", 0,0,0,0,0,0, &si, &pi)
        lea     eax, [ebp+68]
        push    eax                          ; lpProcessInformation
        lea     eax, [ebp]
        push    eax                          ; lpStartupInfo
        push    0                            ; lpCurrentDirectory
        push    0                            ; lpEnvironment
        push    0                            ; dwCreationFlags
        push    0                            ; bInheritHandles
        push    0                            ; lpThreadAttributes
        push    0                            ; lpProcessAttributes
        push    childname                    ; lpCommandLine
        push    0                            ; lpApplicationName
        call    IAT(I_Create)
        test    eax, eax
        jnz     .created
        call    IAT(I_GetLast)
        push    eax
        push    fmt_cfail
        call    IAT(I_printf)
        add     esp, 8
        jmp     .out
.created:
        ; WaitForSingleObject(pi.hProcess, 30000)
        push    30000
        push    dword [ebp+68]
        call    IAT(I_Wait)
        mov     ebx, eax                     ; wait result
        ; GetExitCodeProcess(pi.hProcess, &code)
        lea     eax, [ebp+84]
        push    eax
        push    dword [ebp+68]
        call    IAT(I_GetExit)
        mov     esi, eax                     ; getexit BOOL
        ; CloseHandle(pi.hProcess)
        push    dword [ebp+68]
        call    IAT(I_Close)
        mov     edi, eax                     ; close BOOL
        ; report raw values (push right-to-left: close, code, getexit, wait)
        push    edi
        push    dword [ebp+84]
        push    esi
        push    ebx
        push    fmt_res
        call    IAT(I_printf)
        add     esp, 20
        ; PASS iff wait==0 && getexit!=0 && code==0 && close!=0
        test    ebx, ebx
        jnz     .fail
        test    esi, esi
        jz      .fail
        cmp     dword [ebp+84], 0
        jne     .fail
        test    edi, edi
        jz      .fail
        push    fmt_pass
        call    IAT(I_printf)
        add     esp, 4
        jmp     .out
.fail:
        push    fmt_fail
        call    IAT(I_printf)
        add     esp, 4
.out:
        push    0
        call    IAT(I_Exit)

childname: db 'CRTEST.EXE',0
fmt_cfail: db 'CPTEST: CFAIL e=%u',10,0
fmt_res:   db 'CPTEST: wait=%u getexit=%u code=%u close=%u',10,0
fmt_pass:  db 'CPTEST: PASS',10,0
fmt_fail:  db 'CPTEST: FAIL',10,0
