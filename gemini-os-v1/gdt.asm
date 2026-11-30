; gdt.asm — boot-time GDT used by stage2 for the real->protected-mode hops.
; Selector values must match gdt.h (kernel reloads a superset in tss.c).

CODE_SEG    equ 0x08
DATA_SEG    equ 0x10
CODE16_SEG  equ 0x28

align 4
gdt_start:
    dq 0x0000000000000000      ; 0x00 null

    ; 0x08 kernel code: base 0, limit 4GB, ring0, exec/read, 32-bit
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 10011010b
    db 11001111b
    db 0x00

    ; 0x10 kernel data: base 0, limit 4GB, ring0, read/write, 32-bit
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 10010010b
    db 11001111b
    db 0x00

    ; 0x18 user code: base 0, limit 4GB, ring3, exec/read, 32-bit
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 11111010b
    db 11001111b
    db 0x00

    ; 0x20 user data: base 0, limit 4GB, ring3, read/write, 32-bit
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 11110010b
    db 11001111b
    db 0x00

    ; 0x28 16-bit code: limit 64KB, ring0 — used for the pm16 trampoline
    ; back to real mode after each disk-block copy.
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 10011010b
    db 00000000b
    db 0x00

    ; 0x30 reserved (kernel installs the TSS descriptor at this index later)
    dq 0x0000000000000000

gdt_end:

gdt_descriptor:
    dw gdt_end - gdt_start - 1
    dd gdt_start
