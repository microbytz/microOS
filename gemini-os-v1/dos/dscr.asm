; dscr.com — writes straight to B800:0 video memory (the real 80x25 cell
; buffer) plus int 10h teletype output. dosbox dumps the buffer at exit.
[org 0x100]
[bits 16]
start:
	; clear screen via int 10h scroll
	mov	ax, 0x0600
	mov	bh, 0x07
	xor	cx, cx
	mov	dx, 0x184F
	int	0x10

	; teletype message
	mov	si, tty
.t:	lodsb
	test	al, al
	jz	.direct
	mov	ah, 0x0E
	mov	bx, 0x0007
	int	0x10
	jmp	.t

.direct:
	; write string directly into B800 video memory at row 4
	mov	ax, 0xB800
	mov	es, ax
	mov	di, 160 * 4
	mov	si, msg
	mov	ah, 0x1F		; white on blue
.w:	lodsb
	test	al, al
	jz	.done
	stosw
	jmp	.w
.done:
	mov	ax, 0x4C00
	int	0x21

tty:	db	'DOS: int10h teletype works', 0x0D, 0x0A, 0
msg:	db	'DOS: direct B800 video memory works', 0
