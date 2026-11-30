; CRTEST — wide-char msvcrt + in-memory registry test.
; Exercises _wfopen/fputws/fclose/_waccess/_wstat64i32/fgetws/_wgetcwd/
; _wfullpath plus RegCreateKeyExW/RegSetValueExW/RegQueryValueExW.
; Prints "CRTEST: PASS" or "CRTEST: FAIL m=<bitmask>".
BITS 32
org 0x401000

%define IAT(i)  [0x41414100 + (i)*4]
; flattened import order (must match mk_crtest.py):
%define I_wfopen     0        ; msvcrt — cdecl FILE*(w,w)
%define I_fputws     1        ; cdecl int(w*,FILE*)
%define I_fclose     2        ; cdecl int(FILE*)
%define I_waccess    3        ; cdecl int(w,int)
%define I_wstat      4        ; cdecl int(w,buf)
%define I_fgetws     5        ; cdecl w*(w*,int,FILE*)
%define I_wgetcwd    6        ; cdecl w*(w*,int)
%define I_wfullpath  7        ; cdecl w*(w*,w*,int)
%define I_wcslen     8        ; cdecl int(w*)
%define I_printf     9        ; cdecl
%define I_RegCreate 10        ; advapi32 — stdcall 9 args
%define I_RegSet    11        ; stdcall 6 args
%define I_RegQuery  12        ; stdcall 6 args
%define I_RegClose  13        ; stdcall 1 arg
%define I_Exit      14        ; kernel32 — stdcall

; stack frame (ebp-relative, stable across pushes)
%define STBUF   ebp+0        ; 64B  stat buffer
%define RBUF    ebp+64       ; 256B wide read-back line
%define CWDBUF  ebp+320      ; 256B wide cwd
%define FPBUF   ebp+576      ; 256B wide full path
%define REGBUF  ebp+832      ; 32B  registry value read-back
%define HK      ebp+864      ; 4B   hkey
%define TY      ebp+868      ; 4B   reg type
%define SZ      ebp+872      ; 4B   reg data size
%define FH      ebp+876      ; 4B   FILE*

entry:
        sub     esp, 896
        mov     ebp, esp
        xor     ebx, ebx                     ; fail mask

        ; --- f = _wfopen(L"TEST_W.TXT", L"w"); fputws; fclose ---
        push    wmode_w
        push    wname
        call    IAT(I_wfopen)
        add     esp, 8
        mov     [FH], eax
        test    eax, eax
        jnz     .have_f
        or      ebx, 1
        jmp     .k1
.have_f:
        push    eax
        push    wline
        call    IAT(I_fputws)
        add     esp, 8
        push    dword [FH]
        call    IAT(I_fclose)
        add     esp, 4
.k1:
        ; --- _waccess(L"TEST_W.TXT", 0) == 0 ---
        push    0
        push    wname
        call    IAT(I_waccess)
        add     esp, 8
        test    eax, eax
        jz      .k2
        or      ebx, 2
.k2:
        ; --- _wstat64i32(L"TEST_W.TXT", stbuf) == 0 ---
        lea     eax, [STBUF]
        push    eax
        push    wname
        call    IAT(I_wstat)
        add     esp, 8
        test    eax, eax
        jz      .k3
        or      ebx, 4
.k3:
        ; --- f2=_wfopen(r); fgetws(rbuf,64,f2); wcslen>0; fclose ---
        push    wmode_r
        push    wname
        call    IAT(I_wfopen)
        add     esp, 8
        test    eax, eax
        jz      .rd_bad
        mov     [FH], eax
        push    eax
        push    64
        lea     ecx, [RBUF]
        push    ecx
        call    IAT(I_fgetws)
        add     esp, 12
        test    eax, eax
        jz      .rd_bad
        lea     ecx, [RBUF]
        push    ecx
        call    IAT(I_wcslen)
        add     esp, 4
        test    eax, eax
        jz      .rd_bad
        push    dword [FH]
        call    IAT(I_fclose)
        add     esp, 4
        jmp     .k4
.rd_bad:
        or      ebx, 8
.k4:
        ; --- _wgetcwd(cwdbuf,128) != NULL ---
        push    128
        lea     eax, [CWDBUF]
        push    eax
        call    IAT(I_wgetcwd)
        add     esp, 8
        test    eax, eax
        jnz     .k5
        or      ebx, 16
.k5:
        ; --- _wfullpath(fpbuf,L"TEST_W.TXT",128) != NULL ---
        push    128
        push    wname
        lea     eax, [FPBUF]
        push    eax
        call    IAT(I_wfullpath)
        add     esp, 12
        test    eax, eax
        jnz     .k6
        or      ebx, 32
.k6:
        ; --- RegCreateKeyExW(HKCU,L"Software\CRTest",..,&hk,0) ---
        push    0
        lea     eax, [HK]
        push    eax
        push    0
        push    0xF003F
        push    0
        push    0
        push    0
        push    wsubkey
        push    0x80000001              ; HKEY_CURRENT_USER
        call    IAT(I_RegCreate)
        test    eax, eax
        jnz     .reg_bad
        ; --- RegSetValueExW(hk,L"val",0,REG_SZ,"abc",4) ---
        push    4
        push    regdata
        push    1                       ; REG_SZ
        push    0
        push    wval
        push    dword [HK]
        call    IAT(I_RegSet)
        test    eax, eax
        jnz     .reg_bad
        ; --- RegQueryValueExW(hk,L"val",0,&ty,regbuf,&sz) ---
        mov     dword [SZ], 32
        lea     eax, [SZ]
        push    eax
        lea     eax, [REGBUF]
        push    eax
        lea     eax, [TY]
        push    eax
        push    0
        push    wval
        push    dword [HK]
        call    IAT(I_RegQuery)
        test    eax, eax
        jnz     .reg_bad
        cmp     dword [TY], 1
        jne     .reg_bad
        cmp     dword [SZ], 4
        jne     .reg_bad
        cmp     dword [REGBUF], 0x00636261   ; "abc\0"
        jne     .reg_bad
        push    dword [HK]
        call    IAT(I_RegClose)
        jmp     .done
.reg_bad:
        or      ebx, 64
.done:
        test    ebx, ebx
        jnz     .fail
        push    rfmt_pass
        call    IAT(I_printf)
        add     esp, 4
        jmp     .out
.fail:
        push    ebx
        push    rfmt_fail
        call    IAT(I_printf)
        add     esp, 8
.out:
        push    0
        call    IAT(I_Exit)

wname:     dw 'T','E','S','T','_','W','.','T','X','T',0
wmode_w:   dw 'w',0
wmode_r:   dw 'r',0
wline:     dw 'h','i',32,'w','i','d','e',10,0
wsubkey:   dw 'S','o','f','t','w','a','r','e',92,'C','R','T','e','s','t',0
wval:      dw 'v','a','l',0
regdata:   db 'a','b','c',0
rfmt_pass: db 'CRTEST: PASS',10,0
rfmt_fail: db 'CRTEST: FAIL m=%x',10,0
