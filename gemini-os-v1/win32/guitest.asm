; GUITEST.ASM v2 — mini notepad: frame window + EDIT child + File menu.
; Registers a class, creates frame + builtin EDIT control, attaches a
; menu, self-tests WM_SETTEXT/WM_GETTEXT, then runs the message loop.
BITS 32
org 0x401000

%define IAT(i)  [0x41414100 + (i)*4]
%define I_RegisterClassA    0
%define I_CreateWindowExA   1
%define I_ShowWindow        2
%define I_UpdateWindow      3
%define I_GetMessageA       4
%define I_TranslateMessage  5
%define I_DispatchMessageA  6
%define I_DefWindowProcA    7
%define I_PostQuitMessage   8
%define I_SendMessageA      9
%define I_CreateMenu        10
%define I_AppendMenuA       11
%define I_SetMenu           12
%define I_SetFocus          13
%define I_MoveWindow        14
%define I_printf            15
%define I_ExitProcess       16

%define WM_SETTEXT   0x0C
%define WM_GETTEXT   0x0D
%define WM_COMMAND   0x111

entry:
        push    dword wndclass
        call    IAT(I_RegisterClassA)
        test    eax, eax
        jz      .fail

        ; frame window
        push    dword 0
        push    dword 0
        push    dword 0
        push    dword 0
        push    dword 0x80000000
        push    dword 0x80000000
        push    dword 0x80000000
        push    dword 0x80000000
        push    dword 0x00CF0000            ; WS_OVERLAPPEDWINDOW
        push    dword wintitle
        push    dword clsname
        push    dword 0
        call    IAT(I_CreateWindowExA)
        test    eax, eax
        jz      .fail
        mov     [hwnd], eax

        ; EDIT child (WS_CHILD|WS_VISIBLE = 0x50000000)
        push    dword 0
        push    dword 0
        push    dword 0
        push    eax                       ; parent = frame
        push    dword 390                 ; h
        push    dword 590                 ; w
        push    dword 0                   ; y
        push    dword 0                   ; x
        push    dword 0x50000000
        push    dword 0
        push    dword editcls
        push    dword 0
        call    IAT(I_CreateWindowExA)
        mov     [ehwnd], eax

        ; File menu: New(1001) Exit(1002)
        call    IAT(I_CreateMenu)
        mov     ebx, eax
        push    dword item_new
        push    dword 1001
        push    dword 0
        push    ebx
        call    IAT(I_AppendMenuA)
        push    dword item_exit
        push    dword 1002
        push    dword 0
        push    ebx
        call    IAT(I_AppendMenuA)
        push    ebx
        push    dword [hwnd]
        call    IAT(I_SetMenu)

        push    dword [ehwnd]
        call    IAT(I_SetFocus)

        ; self-test: text roundtrip through the builtin EDIT control
        push    dword teststr
        push    dword 0
        push    dword WM_SETTEXT
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword buf
        push    dword 64
        push    dword WM_GETTEXT
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword buf
        push    dword eax
        push    dword fmt
        call    IAT(I_printf)
        add     esp, 12

        push    dword 5
        push    dword [hwnd]
        call    IAT(I_ShowWindow)
        push    dword [hwnd]
        call    IAT(I_UpdateWindow)

.msgloop:
        lea     eax, [msgbuf]
        push    dword 0
        push    dword 0
        push    dword 0
        push    eax
        call    IAT(I_GetMessageA)
        test    eax, eax
        jz      .done
        lea     eax, [msgbuf]
        push    eax
        call    IAT(I_TranslateMessage)
        lea     eax, [msgbuf]
        push    eax
        call    IAT(I_DispatchMessageA)
        dec     dword [msgcount]        ; bounded loop for the autotest
        jnz     .msgloop
.done:
        push    dword 0
        call    IAT(I_ExitProcess)
.fail:
        push    dword 2
        call    IAT(I_ExitProcess)

; WndProc(hwnd,msg,wp,lp) — stdcall
wndproc:
        push    ebp
        mov     ebp, esp
        mov     eax, [ebp + 12]
        cmp     eax, WM_COMMAND
        je      .cmd
        cmp     eax, 0x05               ; WM_SIZE
        je      .size
        cmp     eax, 0x02               ; WM_DESTROY
        je      .destroy
        push    dword [ebp + 20]
        push    dword [ebp + 16]
        push    dword [ebp + 12]
        push    dword [ebp + 8]
        call    IAT(I_DefWindowProcA)
        jmp     .out
.cmd:
        mov     eax, [ebp + 16]         ; wParam = menu id
        cmp     eax, 1002               ; Exit
        je      .quit
        cmp     eax, 1001               ; New → clear edit
        jne     .def0
        push    dword emptystr
        push    dword 0
        push    dword WM_SETTEXT
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        xor     eax, eax
        jmp     .out
.quit:
        push    dword 0
        call    IAT(I_PostQuitMessage)
        xor     eax, eax
        jmp     .out
.size:
        ; MoveWindow(edit, 0,0, LOWORD(lp), HIWORD(lp))
        mov     ecx, [ebp + 20]
        mov     edx, ecx
        shr     edx, 16
        and     ecx, 0xFFFF
        push    dword 1
        push    edx
        push    ecx
        push    dword 0
        push    dword 0
        push    dword [ehwnd]
        call    IAT(I_MoveWindow)
        xor     eax, eax
        jmp     .out
.destroy:
        push    dword 0
        call    IAT(I_PostQuitMessage)
        xor     eax, eax
        jmp     .out
.def0:
        xor     eax, eax
.out:
        leave
        ret     16

clsname:   db "WBW", 0
editcls:   db "EDIT", 0
wintitle:  db "mini notepad", 0
item_new:  db "New", 0
item_exit: db "Exit", 0
teststr:   db "text via WM_SETTEXT roundtrip", 0
emptystr:  db 0
fmt:       db "EDITTEST: len=%d text=%s", 10, 0

align 4
hwnd:      dd 0
ehwnd:     dd 0
wndclass:
        dd 0
        dd wndproc
        dd 0, 0
        dd 0
        dd 0, 0, 0, 0
        dd clsname
msgcount:  dd 40
msgbuf:    times 28 db 0
buf:       times 64 db 0
