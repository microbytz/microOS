; GUITEST3 — same mini-notepad but menu+accelerators come from .rsrc:
; LoadMenuA(0,1), LoadAcceleratorsA(0,1), TranslateAcceleratorA in loop.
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
%define I_LoadMenuA         10
%define I_SetMenu           11
%define I_LoadAcceleratorsA 12
%define I_TranslateAccelA   13
%define I_SetFocus          14
%define I_MoveWindow        15
%define I_IsDialogMessageA  16
%define I_GetDlgItemTextA   17
%define I_SetDlgItemTextA   18
%define I_printf            19
%define I_ExitProcess       20
%define I_LocalAlloc        21
%define I_LocalSize         22
%define I_DialogBoxParamA   23
%define I_EndDialog         24
%define I_GetDlgItem        25
%define I_DlgBoxInd         26

%define WM_SETTEXT   0x0C
%define WM_GETTEXT   0x0D
%define WM_COMMAND   0x111

entry:
        push    dword wndclass
        call    IAT(I_RegisterClassA)
        test    eax, eax
        jz      .fail

        push    dword 0
        push    dword 0
        push    dword 0
        push    dword 0
        push    dword 0x80000000
        push    dword 0x80000000
        push    dword 0x80000000
        push    dword 0x80000000
        push    dword 0x00CF0000
        push    dword wintitle
        push    dword clsname
        push    dword 0
        call    IAT(I_CreateWindowExA)
        test    eax, eax
        jz      .fail
        mov     [hwnd], eax

        push    dword 0
        push    dword 0
        push    dword 0
        push    eax
        push    dword 200
        push    dword 120
        push    dword 0
        push    dword 0
        push    dword 0x50000004              ; WS_CHILD|WS_VISIBLE|ES_MULTILINE
        push    dword 0
        push    dword editcls
        push    dword 0
        call    IAT(I_CreateWindowExA)
        mov     [ehwnd], eax

        ; menu from .rsrc resource id 1
        push    dword 1
        push    dword 0
        call    IAT(I_LoadMenuA)
        mov     [hmenu], eax
        push    eax
        push    dword fmt_menu
        call    IAT(I_printf)
        add     esp, 8
        push    dword [hmenu]
        push    dword [hwnd]
        call    IAT(I_SetMenu)

        ; accelerators from .rsrc resource id 1
        push    dword 1
        push    dword 0
        call    IAT(I_LoadAcceleratorsA)
        mov     [hacc], eax
        push    eax
        push    dword fmt_acc
        call    IAT(I_printf)
        add     esp, 8

        push    dword [ehwnd]
        call    IAT(I_SetFocus)

        ; ---- EM_* self test: "aa bb cc dd ee ff gg" in 120px edit ----
        push    dword emtext
        push    dword 0
        push    dword WM_SETTEXT
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)

        push    dword 0                       ; EM_GETLINECOUNT
        push    dword 0
        push    dword 0xBA
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    eax
        push    dword fmt_lc
        call    IAT(I_printf)
        add     esp, 8

        push    dword 0                       ; EM_LINEFROMCHAR pos=15
        push    dword 15
        push    dword 0xC9
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    eax
        push    dword fmt_lf
        call    IAT(I_printf)
        add     esp, 8

        push    dword 0                       ; EM_LINEINDEX row=1
        push    dword 1
        push    dword 0xBB
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    eax
        push    dword fmt_li
        call    IAT(I_printf)
        add     esp, 8

        push    dword 5                       ; EM_SETSEL 0..5
        push    dword 0
        push    dword 0xB1
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword selend                  ; EM_GETSEL
        push    dword selstart
        push    dword 0xB0
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword [selend]
        push    dword [selstart]
        push    dword fmt_sel
        call    IAT(I_printf)
        add     esp, 12

        push    dword repstr                  ; EM_REPLACESEL "XYZ"
        push    dword 0
        push    dword 0xC2
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword getbuf                  ; WM_GETTEXT
        push    dword 200
        push    dword 0x0D
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword getbuf
        push    dword fmt_txt
        call    IAT(I_printf)
        add     esp, 8

        push    dword 1                       ; EM_LINESCROLL down 1
        push    dword 0
        push    dword 0xB6
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword 0                       ; EM_GETFIRSTVISIBLELINE
        push    dword 0
        push    dword 0xCE
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    eax
        push    dword fmt_fvl
        call    IAT(I_printf)
        add     esp, 8

        ; ---- EM_UNDO: replace whole text, undo, undo again (toggle) ----
        push    dword 0                       ; GETTEXTLENGTH
        push    dword 0
        push    dword 0x0E
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    eax                           ; SETSEL(0, len)
        push    dword 0
        push    dword 0xB1
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword rep2                    ; REPLACESEL -> text="BBBB"
        push    dword 0
        push    dword 0xC2
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword 0                       ; EM_UNDO
        push    dword 0
        push    dword 0xC7
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword getbuf                  ; GETTEXT
        push    dword 200
        push    dword 0x0D
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword getbuf
        push    dword fmt_u1
        call    IAT(I_printf)
        add     esp, 8
        push    dword 0                       ; EM_UNDO again (redo)
        push    dword 0
        push    dword 0xC7
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword getbuf
        push    dword 200
        push    dword 0x0D
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword getbuf
        push    dword fmt_u2
        call    IAT(I_printf)
        add     esp, 8
        push    dword 0                       ; EM_CANUNDO -> 1
        push    dword 0
        push    dword 0xC6
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    eax
        push    dword fmt_cu
        call    IAT(I_printf)
        add     esp, 8
        push    dword 0                       ; EM_EMPTYUNDOBUFFER
        push    dword 0
        push    dword 0xCD
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword 0                       ; EM_CANUNDO -> 0
        push    dword 0
        push    dword 0xC6
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    eax
        push    dword fmt_cu0
        call    IAT(I_printf)
        add     esp, 8

        ; ---- dialog plumbing: dlgcode + IsDialogMessage + DlgItemText ----
        push    dword 0                       ; SendMessage(eh, 0x87, 0, 0)
        push    dword 0
        push    dword 0x87
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    eax
        push    dword fmt_dcode
        call    IAT(I_printf)
        add     esp, 8

        mov     dword [msgbuf+4], 0x100       ; msg = WM_KEYDOWN
        mov     dword [msgbuf+8], 9           ; wParam = VK_TAB
        push    dword msgbuf
        push    dword [hwnd]
        call    IAT(I_IsDialogMessageA)
        push    eax
        push    dword fmt_idm
        call    IAT(I_printf)
        add     esp, 8

        push    dword dlgtxt                  ; SetDlgItemTextA(hwnd,0,..)
        push    dword 0
        push    dword [hwnd]
        call    IAT(I_SetDlgItemTextA)
        push    dword getbuf                  ; GetDlgItemTextA(hwnd,0,..)
        push    dword 200
        push    dword getbuf
        push    dword 0
        push    dword [hwnd]
        call    IAT(I_GetDlgItemTextA)
        push    dword getbuf
        push    dword fmt_dit
        call    IAT(I_printf)
        add     esp, 8

        ; ---- DialogBoxParamA: RT_DIALOG id 2, dlgproc ends on INITDIALOG ----
        push    dword 0
        push    dword dlgproc
        push    dword [hwnd]
        push    dword 2
        push    dword 0
        call    IAT(I_DialogBoxParamA)
        push    eax
        push    dword fmt_dlg
        call    IAT(I_printf)
        add     esp, 8

        ; ---- truncated template: must return -1, not read OOB ----
        push    dword 8
        push    dword 0
        call    IAT(I_LocalAlloc)
        mov     ecx, eax
        mov     dword [ecx], 0x90C800C0      ; plausible style bits
        mov     dword [ecx+4], 0
        push    dword 0
        push    dword dlgproc
        push    dword [hwnd]
        push    eax
        call    IAT(I_DlgBoxInd)           ; DialogBoxIndirectParamA
        push    eax
        push    dword fmt_trunc
        call    IAT(I_printf)
        add     esp, 8

        ; ---- EM_SETHANDLE/GETHANDLE: app-owned buffer ----
        push    dword 512                     ; LocalAlloc(0, 512)
        push    dword 0
        call    IAT(I_LocalAlloc)
        mov     [hbuf], eax
        push    eax                           ; EM_SETHANDLE
        push    dword 0xBC
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword 0                       ; EM_GETHANDLE
        push    dword 0
        push    dword 0xBD
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    eax
        push    dword [hbuf]
        push    dword fmt_gh
        call    IAT(I_printf)
        add     esp, 12
        push    dword htext                   ; WM_SETTEXT writes our buf
        push    dword 0
        push    dword 0x0C
        push    dword [ehwnd]
        call    IAT(I_SendMessageA)
        push    dword [hbuf]                  ; buffer now owns the text
        push    dword fmt_hb
        call    IAT(I_printf)
        add     esp, 8
        push    dword [hbuf]                  ; LocalSize
        call    IAT(I_LocalSize)
        push    eax
        push    dword fmt_ls
        call    IAT(I_printf)
        add     esp, 8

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
        push    dword [hacc]
        push    dword [hwnd]
        call    IAT(I_TranslateAccelA)
        test    eax, eax
        jnz     .cont                   ; accelerator consumed it
        lea     eax, [msgbuf]
        push    eax
        call    IAT(I_TranslateMessage)
        lea     eax, [msgbuf]
        push    eax
        call    IAT(I_DispatchMessageA)
.cont:
        dec     dword [msgcount]
        jnz     .msgloop
.done:
        push    dword 0
        call    IAT(I_ExitProcess)
.fail:
        push    dword 2
        call    IAT(I_ExitProcess)

wndproc:
        push    ebp
        mov     ebp, esp
        mov     eax, [ebp + 12]
        cmp     eax, WM_COMMAND
        je      .cmd
        cmp     eax, 0x05
        je      .size
        cmp     eax, 0x02
        je      .destroy
        push    dword [ebp + 20]
        push    dword [ebp + 16]
        push    dword [ebp + 12]
        push    dword [ebp + 8]
        call    IAT(I_DefWindowProcA)
        jmp     .out
.cmd:
        mov     eax, [ebp + 16]
        cmp     eax, 1002               ; Exit (menu item or 'x' accel)
        je      .quit
        cmp     eax, 1001               ; New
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
        xor     eax, eax                      ; keep narrow edit for wrap test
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

dlgproc:                                  ; (hwnd,msg,wp,lp) stdcall
        mov     eax, [esp + 8]
        cmp     eax, 0x110                ; WM_INITDIALOG
        jne     .no
        mov     ecx, [esp + 4]            ; hwnd
        push    dword 101
        push    ecx
        call    IAT(I_GetDlgItem)
        push    eax
        push    dword fmt_gdi
        call    IAT(I_printf)
        add     esp, 8
        mov     ecx, [esp + 4]
        push    dword 42
        push    ecx
        call    IAT(I_EndDialog)
        mov     eax, 1
        ret     16
.no:
        xor     eax, eax
        ret     16

clsname:   db "WBW3", 0
editcls:   db "EDIT", 0
wintitle:  db "rsrc notepad", 0
teststr:   db "menu+accel from .rsrc", 0
emptystr:  db 0
fmt_menu:  db "RSRC: LoadMenu -> %x", 10, 0
fmt_acc:   db "RSRC: LoadAccel -> %x", 10, 0
emtext:    db "aa bb cc dd ee ff gg", 0
repstr:    db "XYZ", 0
fmt_lc:    db "EDTEST: lines=%d", 10, 0
fmt_lf:    db "EDTEST: lfromchar=%d", 10, 0
fmt_li:    db "EDTEST: lineindex=%d", 10, 0
fmt_sel:   db "EDTEST: sel=%d..%d", 10, 0
fmt_txt:   db "EDTEST: text=%s", 10, 0
fmt_fvl:   db "EDTEST: firstvis=%d", 10, 0
htext:     db "HANDLEBUF", 0
fmt_gh:    db "EDTEST: gethandle=%x want=%x", 10, 0
fmt_hb:    db "EDTEST: buf=%s", 10, 0
fmt_ls:    db "EDTEST: localsize=%d", 10, 0
rep2:      db "BBBB", 0
fmt_u1:    db "EDTEST: undo1=%s", 10, 0
fmt_u2:    db "EDTEST: undo2=%s", 10, 0
fmt_cu:    db "EDTEST: canundo=%d", 10, 0
fmt_cu0:   db "EDTEST: canundo0=%d", 10, 0
dlgtxt:    db "DLGTXT", 0
fmt_dcode: db "EDTEST: dlgcode=%x", 10, 0
fmt_idm:   db "EDTEST: isdialog=%d", 10, 0
fmt_dit:   db "EDTEST: dlgtext=%s", 10, 0
fmt_dlg:   db "DLG: ret=%d", 10, 0
fmt_gdi:   db "DLG: getitem=%x", 10, 0
fmt_trunc: db "DLG: trunc=%d", 10, 0

align 4
hwnd:      dd 0
ehwnd:     dd 0
hmenu:     dd 0
hacc:      dd 0
wndclass:
        dd 0
        dd wndproc
        dd 0, 0
        dd 0
        dd 0, 0, 0, 0
        dd clsname
msgcount:  dd 40
msgbuf:    times 28 db 0
selstart:  dd 0
selend:    dd 0
hbuf:      dd 0
getbuf:    times 256 db 0
