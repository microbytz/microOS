[org 0x7c00]
KERNEL_OFFSET equ 0x200000
%ifndef KERNEL_SECTORS
KERNEL_SECTORS equ 4862
%endif

    ; Canonicalize CS to 0x0000 in case BIOS jumped to 0x07C0:0x0000
    jmp 0x0000:start

start:
    ; ---- Flat-model setup: DS=ES=SS=0x0000, org=0x7C00 ----
    cli
    xor ax, ax          ; ax = 0x0000
    mov ds, ax          ; DS = 0x0000  (flat, matches org 0x7C00)
    mov es, ax          ; ES = 0x0000
    mov ss, ax          ; SS = 0x0000
    mov sp, 0x7C00      ; stack grows downward below bootloader
    sti

    ; VGA marker to verify bootloader started
    mov ax, 0xB800
    mov es, ax
    mov word [es:0], 0x4F42 ; 'B' in white on blue

    ; Save boot drive (DL is set by BIOS before jumping here).
    mov [BOOT_DRIVE], dl

    ; ---- Load stage2 from disk into 0x0000:0x7E00 ----
    ; Setup DAP (Disk Address Packet) at fixed memory 0x0600 (DS=0)
    mov byte  [0x0600], 0x10       ; DAP size = 16
    mov byte  [0x0601], 0          ; reserved
    mov word  [0x0602], 4          ; Read 4 sectors (stage2)
    mov word  [0x0604], 0x7E00     ; transfer buffer offset 0x7E00
    mov word  [0x0606], 0x0000     ; transfer buffer segment 0x0000
    mov dword [0x0608], 1          ; LBA 1 (sector after boot sector)
    mov dword [0x060C], 0          ; LBA high dword

    ; Prepare drive number (fallback to 0x80 if DL < 0x80)
    mov dl, [BOOT_DRIVE]
    cmp dl, 0x80
    jae .drive_ok
    mov dl, 0x80
.drive_ok:

    ; Retry loop with disk reset
    mov cx, 3
.read_retry:
    push cx
    push dx
    mov si, 0x0600
    mov ah, 0x42
    int 0x13
    jnc .read_success

    ; On failure, reset disk and retry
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

    ; VGA marker to verify disk_load returned
    mov ax, 0xB800
    mov es, ax
    mov word [es:0], 0x4F44 ; 'D' in white on blue

    ; Check if stage2 was loaded correctly by reading first byte at 0x7E00
    mov ax, 0x07E0
    mov ds, ax
    mov al, [0]
    ; Display the first byte as a character at VGA position 2
    mov ah, 0x4F ; white on blue attribute
    mov [es:4], ax ; character at VGA position 2 (offset 4)

    ; Mark that the disk read returned (not necessarily successful).
    ; Serial markers disabled

    ; Restore DS=0 after stage2 check (DS was set to 0x07E0 above)
    xor ax, ax
    mov ds, ax

    ; Reload DL with boot drive for stage2.
    mov dl, [BOOT_DRIVE]

    ; VGA marker to verify we're about to jump to stage2
    mov ax, 0xB800
    mov es, ax
    mov word [es:0], 0x4F4A ; 'J' in white on blue

    ; ---- Far-jump to stage2 at linear 0x7E00 ----
    ; With CS=0x0000, IP=0x7E00 the CPU lands at linear 0x7E00,
    ; where we just loaded stage2.bin.
    ; DL still contains the boot drive number for stage2.
    jmp 0x0000:0x7E00

    ; VGA marker to verify jump failed (should never reach here)
    mov ax, 0xB800
    mov es, ax
    mov word [es:0], 0x4F46 ; 'F' in white on blue (Failed)

    ; Should never reach here.
    cli
    hlt

disk_error:
    ; VGA marker for disk error
    mov ax, 0xB800
    mov es, ax
    mov word [es:0], 0x4F45 ; 'E' in white on blue (Error)
    cli
    hlt

; DAP (Disk Address Packet) for LBA reads
align 16
dap_size db 0x10
dap_reserved db 0
dap_blocks dw 0
dap_offset dw 0
dap_segment dw 0
dap_lba_low dd 0
dap_lba_high dd 0

BOOT_DRIVE db 0

times 510-($-$$) db 0
dw 0xaa55
