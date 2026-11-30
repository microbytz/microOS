; switch_to_pm.asm — leave real mode for protected mode and enter the
; kernel via BEGIN_PM (defined in the including file). Never returns.

switch_to_pm:
    cli
    lgdt [gdt_descriptor]

    mov eax, cr0
    or eax, 1
    mov cr0, eax

    jmp CODE_SEG:.pm_entry

[bits 32]
.pm_entry:
    mov ax, DATA_SEG
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    mov esp, 0x90000         ; safe PM stack below 1MB until the kernel sets its own
    jmp BEGIN_PM
