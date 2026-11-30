#!/usr/bin/env python3
"""Fix PC32 addends in ELF32 relocatable objects converted from COFF.

NASM/COFF keeps 0 in the displacement field of `call`/`jmp` rel32 and the
PE linker treats REL32 as relative to the field's address + 4 implicitly.
ELF R_386_PC32 instead stores the addend in place, so a converted object
carrying 0 lands at S+4 after linking — every call/jmp overshoots by four
bytes (this is what made on-device tcc output crash inside c_start).

For each R_386_PC32 relocation whose target field directly follows an
e8 (call) or e9 (jmp) opcode, add -4 to the stored addend.  Other PC32
fields (.eh_frame self-relative pointers, data refs) are left alone —
for them a 0 addend is already correct.

Usage: python tools/fix_elf_rel32.py file.o [more.o ...]
       python tools/fix_elf_rel32.py lib.a          # rewrites members
"""
import os
import struct
import sys

R_386_PC32 = 2
BRANCH_OPS = (0xE8, 0xE9)   # call rel32, jmp rel32


def fix_obj(data, stats):
    """Patch an ELF32 relocatable image in-place.  data is a bytearray."""
    if len(data) < 52 or data[:4] != b'\x7fELF' or data[4] != 1:
        return                          # not ELF32
    e_shoff = struct.unpack_from('<I', data, 32)[0]
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from('<HHH', data, 46)
    if e_shoff == 0 or e_shnum == 0:
        return
    sh = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        sh.append(struct.unpack_from('<10I', data, off))
    for (sh_name, sh_type, sh_flags, sh_addr, sh_offset, sh_size, sh_link,
         sh_info, sh_addralign, sh_entsize) in sh:
        if sh_type != 9:                # SHT_REL only
            continue
        if sh_entsize == 0:
            sh_entsize = 8
        tgt = sh[sh_info]               # section the relocs apply to
        tgt_off, tgt_size = tgt[4], tgt[5]
        for ro in range(sh_offset, sh_offset + sh_size, sh_entsize):
            r_offset, r_info = struct.unpack_from('<II', data, ro)
            if r_info & 0xFF != R_386_PC32:
                continue
            fo = tgt_off + r_offset
            if fo < 1 or fo + 4 > tgt_off + tgt_size:
                continue
            op = data[fo - 1]
            if op not in BRANCH_OPS:
                continue
            addend = struct.unpack_from('<i', data, fo)[0]
            if addend != 0:
                continue                # already carries a real addend
            struct.pack_into('<i', data, fo, -4)
            stats[0] += 1


def fix_archive(path):
    src = open(path, 'rb').read()
    if not src.startswith(b'!<arch>\n'):
        return 0
    out = bytearray(src[:8])
    pos = 8
    stats = [0]
    while pos + 60 <= len(src):
        hdr = src[pos:pos + 60]
        if hdr[58:60] != b'\x60\n':
            break
        size = int(hdr[48:58].decode().strip())
        body = bytearray(src[pos + 60:pos + 60 + size])
        fix_obj(body, stats)
        out += hdr
        out += body
        pos += 60 + size
        if size & 1:                    # members are 2-byte aligned
            out += b'\n'
            pos += 1
    if stats[0]:
        open(path, 'wb').write(bytes(out))
    return stats[0]


def fix_file(path):
    data = bytearray(open(path, 'rb').read())
    if data.startswith(b'!<arch>\n'):
        return fix_archive(path)
    stats = [0]
    fix_obj(data, stats)
    if stats[0]:
        open(path, 'wb').write(bytes(data))
    return stats[0]


def main():
    for path in sys.argv[1:]:
        n = fix_file(path)
        print(f'{os.path.basename(path)}: {n} addend(s) fixed')


if __name__ == '__main__':
    main()
