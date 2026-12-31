[org 0x7E00]
KERNEL_OFFSET equ 0x200000
ATA_PRDT equ 0x7000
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
%ifndef ATA_FAST_DISABLE
    call try_ata_fast_load
    cmp byte [ata_fast_result], 1
    je .kernel_loaded
%endif
    call load_kernel
.kernel_loaded:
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
ata_fast_result db 0
ata_chunk_count dd 0
ata_pci_addr dd 0
ata_bm_base dw 0
ata_fail_code db 0
ata_msg_probe db 'ATA:probe', 13, 10, 0
ata_msg_fast db 'ATA:fast', 13, 10, 0
ata_msg_fallback db 'ATA:fallback-', 0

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


try_ata_fast_load:
    mov byte [ata_fast_result], 0
    cmp byte [BOOT_DRIVE], 0x80
    jne .ata_done_real
    call enable_a20
    cli
    lgdt [gdt_descriptor]

    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp CODE_SEG:.pm_ata

[bits 32]
.pm_ata:
    mov ax, DATA_SEG
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    call ata_load_kernel_pm
    mov [ata_fast_result], al
    jmp CODE16_SEG:.pm16_leave

[bits 16]
.pm16_leave:
    mov eax, cr0
    and eax, 0xFFFFFFFE
    mov cr0, eax
    jmp 0x0000:.ata_real

.ata_real:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    sti
.ata_done_real:
    ret

[bits 32]
serial32:
    lodsb
    test al, al
    jz .done
    mov dx, 0x3F8
    out dx, al
    jmp serial32
.done:
    ret

ata_wait_not_busy:
    mov ecx, 1000000
.loop:
    mov dx, 0x1F7
    in al, dx
    test al, 0x80
    jz .ready
    loop .loop
    stc
    ret
.ready:
    clc
    ret

ata_select_delay:
    mov ecx, 15
.loop:
    mov dx, 0x3F6
    in al, dx
    loop .loop
    ret

ata_load_kernel_pm:
    mov byte [ata_fail_code], '0'
    mov esi, ata_msg_probe
    call serial32

    xor ebx, ebx
.pci_scan:
    mov eax, ebx
    and eax, 7
    shl eax, 8
    mov edx, ebx
    shr edx, 3
    shl edx, 11
    or eax, edx
    or eax, 0x80000000
    mov esi, eax
    mov dx, 0xCF8
    out dx, eax
    mov dx, 0xCFC
    in eax, dx
    cmp ax, 0xFFFF
    je .pci_next
    mov eax, esi
    or eax, 8
    mov dx, 0xCF8
    out dx, eax
    mov dx, 0xCFC
    in eax, dx
    mov ecx, eax
    shr ecx, 16
    cmp cx, 0x0101
    jne .pci_next
    test eax, 0x8000
    jz .pci_next
    test eax, 0x0100
    jz .pci_found
.pci_next:
    inc ebx
    cmp ebx, 256
    jb .pci_scan
    mov byte [ata_fail_code], 'P'
    jmp .fail

.pci_found:
    mov [ata_pci_addr], esi
    mov eax, esi
    or eax, 4
    mov dx, 0xCF8
    out dx, eax
    mov dx, 0xCFC
    in ax, dx
    or ax, 5
    out dx, ax

    mov eax, esi
    or eax, 0x20
    mov dx, 0xCF8
    out dx, eax
    mov dx, 0xCFC
    in eax, dx
    test al, 1
    jnz .bar_ok
    mov byte [ata_fail_code], 'B'
    jmp .fail
.bar_ok:
    and eax, 0xFFFC
    mov [ata_bm_base], ax

    mov ebp, 5
    mov edi, KERNEL_OFFSET
    mov ebx, KERNEL_SECTORS

.next_chunk:
    test ebx, ebx
    jz .success
    mov ecx, ebx
    cmp ecx, 128
    jbe .count_ready
    mov ecx, 128
.count_ready:
    mov [ata_chunk_count], ecx

    mov [ATA_PRDT], edi
    mov eax, ecx
    shl eax, 9
    cmp eax, 65536
    jne .count_bytes
    xor eax, eax
.count_bytes:
    mov [ATA_PRDT + 4], ax
    mov word [ATA_PRDT + 6], 0x8000

    movzx edx, word [ata_bm_base]
    add edx, 4
    mov eax, ATA_PRDT
    out dx, eax
    movzx edx, word [ata_bm_base]
    add edx, 2
    mov al, 0x06
    out dx, al
    movzx edx, word [ata_bm_base]
    mov al, 0x08
    out dx, al

    call ata_wait_not_busy
    jnc .ata_ready
    mov byte [ata_fail_code], 'W'
    jmp .fail
.ata_ready:
    mov eax, ebp
    shr eax, 24
    and al, 0x0F
    or al, 0xE0
    mov dx, 0x1F6
    out dx, al
    call ata_select_delay

    mov eax, [ata_chunk_count]
    mov dx, 0x1F2
    out dx, al
    mov eax, ebp
    mov dx, 0x1F3
    out dx, al
    shr eax, 8
    mov dx, 0x1F4
    out dx, al
    shr eax, 8
    mov dx, 0x1F5
    out dx, al
    mov dx, 0x1F7
    mov al, 0xC8
    out dx, al

    movzx edx, word [ata_bm_base]
    mov al, 0x09
    out dx, al
    mov ecx, 20000000
.dma_wait:
    movzx edx, word [ata_bm_base]
    add edx, 2
    in al, dx
    test al, 0x06
    jnz .dma_done
    loop .dma_wait
    mov byte [ata_fail_code], 'T'
    jmp .fail
.dma_done:
    mov ah, al
    movzx edx, word [ata_bm_base]
    xor al, al
    out dx, al
    movzx edx, word [ata_bm_base]
    add edx, 2
    mov al, 0x06
    out dx, al
    test ah, 0x04
    jnz .dma_interrupt_seen
    mov byte [ata_fail_code], 'D'
    jmp .fail
.dma_interrupt_seen:
    test ah, 0x02
    jz .dma_status_ok
    mov byte [ata_fail_code], 'E'
    jmp .fail
.dma_status_ok:

    call ata_wait_not_busy
    jnc .ata_final_ready
    mov byte [ata_fail_code], 'w'
    jmp .fail
.ata_final_ready:
    mov dx, 0x1F7
    in al, dx
    test al, 0x01
    jz .ata_final_ok
    mov byte [ata_fail_code], 'e'
    jmp .fail
.ata_final_ok:

    mov eax, [ata_chunk_count]
    add ebp, eax
    sub ebx, eax
    shl eax, 9
    add edi, eax
    jmp .next_chunk

.success:
    mov esi, ata_msg_fast
    call serial32
    mov eax, 1
    ret
.fail:
    mov esi, ata_msg_fallback
    call serial32
    mov dx, 0x3F8
    mov al, [ata_fail_code]
    out dx, al
    mov al, 13
    out dx, al
    mov al, 10
    out dx, al
    xor eax, eax
    ret

[bits 16]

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
