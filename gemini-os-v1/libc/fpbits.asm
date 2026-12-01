; libgcc float<->int64 helpers for the freestanding i386 link (no libgcc.a).
; i386 SysV: integer args at [esp+4..], float/double args the same;
; float/double results returned in st(0), int64 in edx:eax.
BITS 32
section .text

global ___fixdfdi
___fixdfdi:                          ; double [esp+4] -> int64 edx:eax, trunc
        sub     esp, 12
        fnstcw  [esp]               ; save control word
        movzx   eax, word [esp]
        or      ax, 0x0c00          ; RC=11: round toward zero
        mov     [esp+2], ax
        fldcw   [esp+2]
        fistp   qword [esp+4]       ; stores + pops
        fldcw   [esp]               ; restore
        mov     eax, [esp+4]
        mov     edx, [esp+8]
        add     esp, 12
        ret

global ___floatdidf
___floatdidf:                        ; int64 [esp+4] -> double st(0)
        fild    qword [esp+4]
        ret

global ___truncdfsf2
___truncdfsf2:                       ; double [esp+4] -> float st(0)
        sub     esp, 4
        fld     qword [esp+8]
        fstp    dword [esp]         ; round to float precision
        fld     dword [esp]
        add     esp, 4
        ret
