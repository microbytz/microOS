; ERRECHO — stderr/stdout separation child for ERRTEST.
; Writes "ERRMARK!" to stderr and "OUTMARK!" to stdout.
BITS 32
org 0x401000

%define IAT(i)  [0x41414100 + (i)*4]
%define I_GetStd  0          ; GetStdHandle — stdcall 1
%define I_Write   1          ; WriteFile — stdcall 5
%define I_Exit    2          ; ExitProcess — stdcall 1

entry:
        sub     esp, 8
        mov     ebp, esp                     ; nwritten @ebp
        push    -12                          ; STD_ERROR_HANDLE
        call    IAT(I_GetStd)
        mov     ebx, eax                     ; hErr
        push    -11                          ; STD_OUTPUT_HANDLE
        call    IAT(I_GetStd)
        mov     esi, eax                     ; hOut
        ; WriteFile(hErr, errmark, 8, &n, 0)
        push    0
        push    ebp
        push    8
        push    errmark
        push    ebx
        call    IAT(I_Write)
        ; WriteFile(hOut, outmark, 8, &n, 0)
        push    0
        push    ebp
        push    8
        push    outmark
        push    esi
        call    IAT(I_Write)
        push    0
        call    IAT(I_Exit)

errmark: db 'ERRMARK!'
outmark: db 'OUTMARK!'
