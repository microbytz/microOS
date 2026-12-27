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

%ifndef KERNEL_PRELOADED
    call load_kernel
%endif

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
max_read_sectors dw 127
batch_count dw 0
batch_sectors times 4 dw 0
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
    mov word [batch_count], 0

.load_loop:
    ; Read up to four BIOS-sized chunks into separate 64KiB-aligned
    ; conventional-memory buffers, then copy all of them in one protected-mode
    ; visit. Repeated real/protected-mode transitions are expensive under
    ; emulation, so batching reduces large-kernel load time.
    mov ax, [batch_count]
    cmp ax, 4
    jae .copy_batch

    mov ax, [remaining_sectors]
    cmp ax, 0
    jne .read_chunk
    cmp word [batch_count], 0
    jne .copy_batch
    jmp .load_done

.read_chunk:
    cmp ax, [max_read_sectors]
    jbe .use_remaining
    mov ax, [max_read_sectors]
.use_remaining:
    mov [sectors_to_read], ax

    ; DAP at 0x0600. Buffer N is physical 0x10000 + N*0x10000.
    ; Keep the slots below 0x50000; high conventional memory may be used by
    ; the BIOS or EBDA. A 127-sector chunk is 65024 bytes and stays inside
    ; its 64KiB slot.
    mov byte  [0x0600], 0x10
    mov byte  [0x0601], 0
    mov ax, [sectors_to_read]
    mov word  [0x0602], ax
    mov word  [0x0604], 0x0000
    mov ax, [batch_count]
    shl ax, 12
    add ax, 0x1000
    mov word  [0x0606], ax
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

    ; Some BIOSes reject large EDD transfers. Fall back to the traditional
    ; 64-sector chunks once, rather than failing the boot.
    cmp word [max_read_sectors], 127
    jne disk_error
    cmp word [sectors_to_read], 64
    jbe disk_error
    mov word [max_read_sectors], 64
    mov ax, 64
    mov [sectors_to_read], ax
    mov word [0x0602], ax
    mov cx, 3
    jmp .read_retry

.read_success:
    pop dx
    pop cx

    mov di, [batch_count]
    shl di, 1
    mov ax, [sectors_to_read]
    mov [batch_sectors + di], ax
    inc word [batch_count]

    mov ax, [sectors_to_read]
    add [disk_start_sector], ax
    sub [remaining_sectors], ax
    jmp .load_loop

.copy_batch:
    call enable_a20
    call copy_loaded_batch
    mov word [batch_count], 0
    jmp .load_loop

.load_done:
    ret

; Copy the batched BIOS buffers to [dest_linear] via one protected-mode
; visit. Real mode cannot write above the 64KB segment limit even with A20.
copy_loaded_batch:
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

    xor ebx, ebx
.pm_batch_loop:
    movzx eax, word [batch_count]
    cmp ebx, eax
    jae .pm_batch_done

    mov esi, ebx
    shl esi, 16                 ; chunks use 64KiB slots from 0x10000
    add esi, 0x10000
    mov edi, [dest_linear]
    movzx ecx, word [batch_sectors + ebx*2]
    shl ecx, 7                  ; sectors * 128 dwords
    cld
    rep movsd

    movzx eax, word [batch_sectors + ebx*2]
    shl eax, 9
    add [dest_linear], eax
    inc ebx
    jmp .pm_batch_loop

.pm_batch_done:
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
