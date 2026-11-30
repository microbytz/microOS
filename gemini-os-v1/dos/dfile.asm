; dfile.com — exercises int 21h file create/write/read through dosbox.
[org 0x100]
[bits 16]
start:
	; create C:\DOS_OUT.TXT
	mov	dx, fname
	xor	cx, cx
	mov	ah, 0x3C
	int	0x21
	jc	.fail
	mov	bx, ax

	; write "file roundtrip ok"
	mov	dx, content
	mov	cx, contlen
	mov	ah, 0x40
	int	0x21

	; close
	mov	ah, 0x3E
	int	0x21

	; reopen read-only
	mov	dx, fname
	mov	ax, 0x3D00
	int	0x21
	jc	.fail
	mov	bx, ax

	; read 64 bytes into buf
	mov	dx, buf
	mov	cx, 64
	mov	ah, 0x3F
	int	0x21
	jc	.fail
	mov	si, buf
	add	si, ax
	mov	byte [si], '$'
	mov	dx, buf
	mov	ah, 0x09
	int	0x21

	mov	ax, 0x4C07		; exit 7
	int	0x21
.fail:
	mov	ax, 0x4C01
	int	0x21

fname:	db	'C:\DOS_OUT.TXT', 0
content: db	'DOS: file roundtrip ok', 0x0D, 0x0A
contlen	equ	$ - content
buf:	times	80 db 0
