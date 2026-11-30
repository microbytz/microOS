#!/usr/bin/env python3
"""Build a minimal ELF32 executable around a flat code payload.

Produces ELFTEST.ELF: a real ELF32/ET_EXEC/i386 binary whose single PT_LOAD
segment maps `code` at 0x08040000, entry = same. The payload is position-
independent test code for exercising the kernel's ELF loader + FPU support:
it runs a few x87 ops, writes marker bytes to a fixed user address, and exits
via SYS_PROCESS_EXIT.

Usage: python tools/make_test_elf.py  ->  ELFTEST.ELF (source embedded below)
"""
import struct, sys

USER_BASE = 0x08040000

# Hand-assembled payload (NASM-free): compute 3.5+3.5 via x87, store to
# memory, verify the stored result == 7, and only then exit(0). If the FPU
# path is broken the app hangs instead of exiting — a silent PASS is
# impossible, so `PROC: exit` in the serial log is a real proof.
code = bytes([
    0xDB, 0xE3,                    # fninit
    0xDD, 0x05, 0x00, 0x00, 0x00, 0x00,   # fld qword [patched -> pi_val]
    0xD8, 0xC0,                    # fadd st0,st0        (3.5 + 3.5 = 7.0)
    0xDB, 0x1D, 0x00, 0x00, 0x00, 0x00,   # fistp dword [patched -> out]
    0x83, 0x3D, 0x00, 0x00, 0x00, 0x00, 0x07,  # cmp dword [out], 7
    0x75, 0xFE,                    # jne $ (hang — test failed)
    0xB8, 0x0C, 0x00, 0x00, 0x00,  # mov eax, 12 (SYS_PROCESS_EXIT)
    0xCD, 0x80,                    # int 0x80
    0xF4,                          # hlt
])
# Layout: code, then pi_val (8B), then out (4B)
pi_val_off = len(code)
out_off = pi_val_off + 8
payload = bytearray(code)
payload += struct.pack('<d', 3.5)          # pi_val dq 3.5
payload += struct.pack('<i', 0)            # out dd 0

# Patch absolute operand addresses (offsets of fld, fistp, cmp operands)
seg_base = USER_BASE
payload[4:8]   = struct.pack('<I', seg_base + pi_val_off)   # fld operand
payload[12:16] = struct.pack('<I', seg_base + out_off)      # fistp operand
payload[18:22] = struct.pack('<I', seg_base + out_off)      # cmp operand

ehsize, phentsize, phnum = 52, 32, 1
phoff = ehsize
data_off = ehsize + phentsize * phnum   # == 84

ehdr = struct.pack('<16s HH IIIII HHHHHH',
    b'\x7fELF' + bytes([1,1,1]) + bytes(9),   # ident: ELF32, LSB, current
    2,            # ET_EXEC
    3,            # EM_386
    1,            # version
    seg_base,     # entry
    phoff, 0, 0,  # phoff, shoff, flags
    ehsize, phentsize, phnum,
    0, 0, 0)      # no sections

phdr = struct.pack('<IIIIIIII',
    1,            # PT_LOAD
    data_off,     # file offset
    seg_base, seg_base,  # vaddr, paddr
    len(payload), # filesz
    len(payload), # memsz
    0x7,          # RWX
    0x1000)       # align

open('ELFTEST.ELF', 'wb').write(ehdr + phdr + bytes(payload))
print(f'ELFTEST.ELF: {data_off + len(payload)} bytes, entry 0x{seg_base:08x}')
