; dhello.com — minimal real-mode hello world for dosbox.
[org 0x100]
[bits 16]
start:
	mov	dx, msg
	mov	ah, 0x09
	int	0x21
	mov	ax, 0x4C42		; exit code 0x42
	int	0x21
msg:	db	'DOS: hello from a real .COM!', 0x0D, 0x0A, '$'
