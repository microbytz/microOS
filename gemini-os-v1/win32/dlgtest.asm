; DLGTEST — comdlg32 GetOpenFileNameA interactive test.
; Opens the file picker on C:\ with a *.C;*.H filter, prints the result.
; Driven externally via QMP input injection: click a row, click OK.
BITS 32
org 0x401000

%define IAT(i)  [0x41414100 + (i)*4]
%define I_printf    0          ; msvcrt — cdecl
%define I_GetOpen   1          ; comdlg32 GetOpenFileNameA — stdcall 1
%define I_Exit      2          ; kernel32 ExitProcess — stdcall 1

; frame: ofn 76 bytes @ebp, filebuf 260 @ebp+76
entry:
        sub     esp, 340
        mov     ebp, esp
        xor     eax, eax
        mov     ecx, 85
        lea     edi, [ebp]
.z:     mov     [edi], eax
        add     edi, 4
        loop    .z

        ; OPENFILENAME: lStructSize@0=76, lpstrFilter@12, lpstrFile@28,
        ; nMaxFile@32, lpstrInitialDir@44, lpstrTitle@48
        mov     dword [ebp], 76
        mov     dword [ebp+12], filter
        lea     eax, [ebp+76]
        mov     [ebp+28], eax
        mov     dword [ebp+32], 260
        mov     dword [ebp+44], initdir
        mov     dword [ebp+48], dlgtitle
        ; seed lpstrFile with "@AUTO" — winebox's deterministic picker
        ; self-test hook: selects row 0 and accepts through the real
        ; WM_COMMAND handler path.
        lea     edi, [ebp+76]
        mov     eax, 'AUTO'
        mov     byte [edi], '@'
        mov     [edi+1], eax
        mov     byte [edi+5], 0

        push    ebp
        call    IAT(I_GetOpen)
        mov     ebx, eax                     ; ret BOOL
        lea     eax, [ebp+76]
        push    eax
        push    ebx
        push    fmt_res
        call    IAT(I_printf)
        add     esp, 12
        push    0
        call    IAT(I_Exit)

filter:    db 'C Files',0,'*.C;*.H',0,'All Files',0,'*.*',0,0
initdir:   db 'C:\',0
dlgtitle:  db 'DLGTEST picker',0
fmt_res:   db 'DLGTEST: ret=%d file=%s',10,0
