#!/usr/bin/env python3
"""Wrap a flat NASM binary (org 0x08048000) as ELF32/ET_EXEC i386 with a
PT_GNU_STACK header so elf.c detects the Linux personality.
Usage: python tools/mklinuxelf.py flat.bin OUT.ELF"""
import struct, sys
BASE = 0x08048000
src, dst = sys.argv[1], sys.argv[2]
code = open(src, 'rb').read()
ehsize, phentsize, phnum = 52, 32, 2
phoff = ehsize
data_off = ehsize + phentsize * phnum
ehdr = struct.pack('<16s HH IIIII HHHHHH',
    b'\x7fELF' + bytes([1,1,1]) + bytes(9),
    2, 3, 1, BASE, phoff, 0, 0, ehsize, phentsize, phnum, 0, 0, 0)
def ph(t, off, va, fsz, msz, fl, al):
    return struct.pack('<IIIIIIII', t, off, va, va, fsz, msz, fl, al)
out  = ph(1, data_off, BASE, len(code), len(code), 7, 0x1000)   # PT_LOAD RWX
out += ph(0x6474e551, 0, 0, 0, 0, 6, 0x10)                     # PT_GNU_STACK RW
open(dst, 'wb').write(ehdr + out + code)
print(f'{dst}: {len(code)}B payload at 0x{BASE:08x}')
