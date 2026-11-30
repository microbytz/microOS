[org 0x7E00]
KERNEL_OFFSET equ 0x200000
%ifndef KERNEL_SECTORS
KERNEL_SECTORS equ 6000
%endif

    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x9000
    mov [BOOT_DRIVE], dl
    sti

    ; --- Initialize COM1 serial port (0x3F8) ---
    mov dx, 0x3F9
    xor al, al
    out dx, al
    mov dx, 0x3FB
    mov al, 0x80
    out dx, al
    mov dx, 0x3F8
    mov al, 12
    out dx, al
    mov dx, 0x3F9
    xor al, al
    out dx, al
    mov dx, 0x3FB
    mov al, 0x03
    out dx, al
    mov dx, 0x3FA
    mov al, 0xC7
    out dx, al
    mov dx, 0x3FC
    mov al, 0x03
    out dx, al

    ; Serial: stage2 entered
    mov dx, 0x3F8
    mov al, 'S'
    out dx, al
    mov al, '2'
    out dx, al
    mov al, 13
    out dx, al
    mov al, 10
    out dx, al

    call set_vesa_mode

    mov dx, 0x3F8
    mov al, 'L'
    out dx, al
    mov al, 'K'
    out dx, al
    mov al, 13
    out dx, al
    mov al, 10
    out dx, al

    call load_kernel

    mov dx, 0x3F8
    mov al, 'O'
    out dx, al
    mov al, 'K'
    out dx, al
    mov al, 13
    out dx, al
    mov al, 10
    out dx, al

    cli
    call switch_to_pm

    cli
    hlt

BOOT_DRIVE db 0
remaining_sectors dw 0
dest_linear dd 0
sectors_to_read dw 0
disk_start_sector dw 5  ; boot=0, stage2=1-4, kernel=5+

; ---- 16-BIT CODE ----
set_vesa_mode:
    push ax
    push bx
    push cx
    push di
    push es

    xor ax, ax
    mov es, ax
    mov di, 0x0600

    mov ax, 0x4F01
    mov cx, 0x118
    int 0x10
    cmp ax, 0x004F
    jne .fail

    mov si, 0x0600
    mov di, 0x0500
    mov cx, 128
    rep movsw

    mov ax, 0x4F02
    mov bx, 0x4118
    int 0x10
    cmp ax, 0x004F
    jne .fail
    jmp .done

.fail:
    mov dword [0x0500], 0

.done:
    pop es
    pop di
    pop cx
    pop bx
    pop ax
    ret

load_kernel:
    mov word [remaining_sectors], KERNEL_SECTORS
    mov dword [dest_linear], KERNEL_OFFSET

.load_loop:
    mov ax, [remaining_sectors]
    cmp ax, 0
    je .load_done

    cmp ax, 16
    jbe .use_remaining
    mov ax, 16
.use_remaining:
    mov [sectors_to_read], ax

    ; DAP at 0x0600 — buffer at physical 0x50000 (seg 0x5000)
    mov byte  [0x0600], 0x10
    mov byte  [0x0601], 0
    mov ax, [sectors_to_read]
    mov word  [0x0602], ax
    mov word  [0x0604], 0x0000
    mov word  [0x0606], 0x5000
    mov ax, [disk_start_sector]
    mov word  [0x0608], ax
    mov word  [0x060A], 0
    mov dword [0x060C], 0

    mov dl, [BOOT_DRIVE]
    cmp dl, 0x80
    jae .drive_ok
    mov dl, 0x80
.drive_ok:

    mov cx, 3
.read_retry:
    push cx
    push dx
    mov si, 0x0600
    mov ah, 0x42
    int 0x13
    jnc .read_success

    xor ax, ax
    pop dx
    push dx
    int 0x13
    pop dx
    pop cx
    dec cx
    jnz .read_retry
    jmp disk_error

.read_success:
    pop dx
    pop cx

    ; Serial: '.' after successful read
    push dx
    mov dx, 0x3F8
    mov al, '.'
    out dx, al
    pop dx

    call enable_a20
    call copy_loaded_block

    mov ax, [sectors_to_read]
    movzx eax, ax
    shl eax, 9
    add [dest_linear], eax

    mov ax, [sectors_to_read]
    add [disk_start_sector], ax
    sub [remaining_sectors], ax
    jmp .load_loop

.load_done:
    ret

; Copy BIOS buffer (phys 0x50000) -> [dest_linear] via a brief protected-mode
; visit. Real mode cannot write above the 64KB segment limit even with A20.
copy_loaded_block:
    cli
    lgdt [gdt_descriptor]

    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp CODE_SEG:.pm_copy

[bits 32]
.pm_copy:
    mov ax, DATA_SEG
    mov ds, ax
    mov es, ax

    mov esi, 0x50000
    mov edi, [dest_linear]
    movzx ecx, word [sectors_to_read]
    shl ecx, 7                  ; sectors * 128 dwords
.copy_dwords:
    mov eax, [esi]
    mov [edi], eax
    add esi, 4
    add edi, 4
    dec ecx
    jnz .copy_dwords

    ; Load 16-bit CS while still in protected mode, then clear PE.
    jmp CODE16_SEG:.pm16_leave

[bits 16]
.pm16_leave:
    mov eax, cr0
    and eax, 0xFFFFFFFE
    mov cr0, eax
    jmp 0x0000:.copy_real

.copy_real:
    xor ax, ax
    mov ds, ax
    mov es, ax
    ; SS:SP still hold the pre-call real-mode stack (return address intact).
    sti
    ret

disk_error:
    mov cl, ah
    mov dx, 0x3F8
    mov al, 'E'
    out dx, al
    mov al, cl
    out dx, al
    mov al, 13
    out dx, al
    mov al, 10
    out dx, al
    cli
    hlt

enable_a20:
    in al, 0x92
    or al, 00000010b
    out 0x92, al
    ret

%include "gdt.asm"
%include "switch_to_pm.asm"

[bits 32]
BEGIN_PM:
    mov dx, 0x3F8
    mov al, 'K'
    out dx, al
    mov al, 13
    out dx, al
    mov al, 10
    out dx, al
    jmp KERNEL_OFFSET

times 2048-($-$$) db 0
