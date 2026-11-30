#!/usr/bin/env python
# build_pe.py — wrap a flat 32-bit code blob (org 0x401000) into a minimal
# PE32 console/GUI exe. Builds a real import directory; patches
# `call dword [0x41414100+i*4]` placeholders to actual IAT RVAs.
import struct, sys

IMAGE_BASE = 0x400000
TEXT_RVA   = 0x1000
IDATA_RVA  = 0x3000
FILE_ALIGN = 0x200
SEC_ALIGN  = 0x1000
HDR_SIZE   = 0x200          # size of headers (all before .text raw)

# (dll, [names...]) — import index = position in flattened list
IMPORTS = [
    ("user32.dll", [
        "RegisterClassA", "CreateWindowExA", "ShowWindow", "UpdateWindow",
        "GetMessageA", "TranslateMessage", "DispatchMessageA",
        "DefWindowProcA", "PostQuitMessage", "SendMessageA",
        "CreateMenu", "AppendMenuA", "SetMenu", "SetFocus", "MoveWindow",
    ]),
    ("msvcrt.dll", ["printf"]),
    ("kernel32.dll", ["ExitProcess"]),
]

RSRC_RVA = 0x4000

def _res_tree(resources):
    """resources = [(type_id, name_id, data_bytes), ...]
    Emits a 3-level PE resource directory (type→name→lang=1033)."""
    types = {}
    for t, n, d in resources:
        types.setdefault(t, []).append((n, d))
    # layout: root dir | per-type dirs | per-name dirs | data entries | data
    n_t = len(types)
    off = 16 + n_t * 8                      # after root hdr+entries
    l2_off, l3_off, de_off = {}, {}, {}
    cur = off
    for t, items in types.items():
        l2_off[t] = cur
        cur += 16 + len(items) * 8
    for t, items in types.items():
        for n, d in items:
            l3_off[(t, n)] = cur
            cur += 16 + 8
    for t, items in types.items():
        for n, d in items:
            de_off[(t, n)] = cur
            cur += 16
    data_off = cur
    out = bytearray(cur)
    data_blob = bytearray()
    struct.pack_into('<IIHHHH', out, 0, 0, 0, 0, 0, 0, len(types))
    i = 0
    for t, items in types.items():
        struct.pack_into('<II', out, 16 + i * 8, t,
                         l2_off[t] | 0x80000000)
        i += 1
    for t, items in types.items():
        struct.pack_into('<IIHHHH', out, l2_off[t], 0, 0, 0, 0, 0, len(items))
        for j, (n, d) in enumerate(items):
            struct.pack_into('<II', out, l2_off[t] + 16 + j * 8, n,
                             l3_off[(t, n)] | 0x80000000)
    for t, items in types.items():
        for n, d in items:
            struct.pack_into('<IIHHHH', out, l3_off[(t, n)],
                             0, 0, 0, 0, 0, 1)
            struct.pack_into('<II', out, l3_off[(t, n)] + 16, 1033,
                             de_off[(t, n)])
    for t, items in types.items():
        for n, d in items:
            while len(data_blob) % 4: data_blob += b'\0'
            struct.pack_into('<IIII', out, de_off[(t, n)],
                             IMAGE_BASE + RSRC_RVA + data_off + len(data_blob),
                             len(d), 0, 0)
            data_blob += d
    return bytes(out) + bytes(data_blob)

def build(src, dst, subsystem, resources=None):
    blob = open(src, 'rb').read()

    # ---- assign import entry addresses ----
    # layout in .idata: descriptors | ILTs | IATs | hintnames | dllnames
    entries = []                    # (dll, name, ilt_rva, iat_rva)
    n_desc = len(IMPORTS) + 1
    off = IDATA_RVA + n_desc * 20   # after descriptors
    for dll, names in IMPORTS:
        ilt = off; off += 4 * (len(names) + 1)
        iat = off; off += 4 * (len(names) + 1)
        for i, nm in enumerate(names):
            entries.append((dll, nm, ilt + 4 * i, iat + 4 * i))
    # hint/name strings + dll names
    hna = {}
    dna = {}
    str_rva = off
    for dll, nm, _, _ in entries:
        if nm not in hna:
            hna[nm] = str_rva
            str_rva += 2 + len(nm) + 1
            if str_rva & 1: str_rva += 1
    for dll, _ in IMPORTS:
        dna[dll] = str_rva
        str_rva += len(dll) + 1
        if str_rva & 1: str_rva += 1
    idata_size = str_rva - IDATA_RVA

    idata = bytearray(idata_size)
    # descriptors
    di = 0
    for dll, names in IMPORTS:
        first_ilt = min(e[2] for e in entries if e[0] == dll)
        first_iat = min(e[3] for e in entries if e[0] == dll)
        struct.pack_into('<IIIII', idata, di * 20,
                         first_ilt, 0, 0, dna[dll], first_iat)
        di += 1
    # ILTs + IATs
    for dll, nm, ilt, iat in entries:
        struct.pack_into('<I', idata, ilt - IDATA_RVA, hna[nm])
        struct.pack_into('<I', idata, iat - IDATA_RVA, hna[nm])
    # strings
    for nm, rva in hna.items():
        struct.pack_into('<H', idata, rva - IDATA_RVA, 0)
        idata[rva - IDATA_RVA + 2:rva - IDATA_RVA + 2 + len(nm)] = nm.encode()
    for dll, rva in dna.items():
        idata[rva - IDATA_RVA:rva - IDATA_RVA + len(dll)] = dll.encode()

    # ---- patch call placeholders in the blob ----
    # `call dword [0x41414100+i*4]` = FF 15 XX XX XX XX little-endian
    idx2rva = {i: e[3] + IMAGE_BASE for i, e in enumerate(entries)}
    blob = bytearray(blob)
    i = 0
    while True:
        i = blob.find(b'\xff\x15', i)
        if i < 0: break
        va = struct.unpack_from('<I', blob, i + 2)[0]
        if 0x41414100 <= va < 0x41414100 + len(entries) * 4:
            idx = (va - 0x41414100) // 4
            struct.pack_into('<I', blob, i + 2, idx2rva[idx])
            i += 6
        else:
            i += 2

    # ---- headers ----
    text_raw_size = (len(blob) + FILE_ALIGN - 1) & ~(FILE_ALIGN - 1)
    idata_raw_off = HDR_SIZE + text_raw_size
    idata_raw_size = (idata_size + FILE_ALIGN - 1) & ~(FILE_ALIGN - 1)
    rsrc = _res_tree(resources) if resources else b''
    rsrc_raw_off = idata_raw_off + idata_raw_size
    rsrc_raw_size = (len(rsrc) + FILE_ALIGN - 1) & ~(FILE_ALIGN - 1)
    nsec = 3 if rsrc else 2
    size_image = (RSRC_RVA + ((len(rsrc) + SEC_ALIGN - 1) & ~(SEC_ALIGN - 1))) \
        if rsrc else IDATA_RVA + ((idata_size + SEC_ALIGN - 1) & ~(SEC_ALIGN - 1))

    mz = bytearray(0x40)
    mz[0:2] = b'MZ'
    struct.pack_into('<I', mz, 0x3C, 0x80)
    pe_sig = b'PE\0\0'
    coff = struct.pack('<HHIIIHH',
                       0x14C,            # machine i386
                       nsec,             # sections
                       0, 0, 0,
                       0xE0,             # sizeof optional hdr
                       0x030F)           # chars: exe, 32bit, relocs stripped
    opt = bytearray(0xE0)
    struct.pack_into('<H', opt, 0, 0x10B)               # PE32
    struct.pack_into('<I', opt, 16, TEXT_RVA)           # entry
    struct.pack_into('<I', opt, 20, TEXT_RVA)           # base of code
    struct.pack_into('<I', opt, 24, IDATA_RVA)          # base of data
    struct.pack_into('<I', opt, 28, IMAGE_BASE)
    struct.pack_into('<I', opt, 32, SEC_ALIGN)
    struct.pack_into('<I', opt, 36, FILE_ALIGN)
    struct.pack_into('<HHHHHH', opt, 40, 4, 0, 0, 0, 4, 0)
    struct.pack_into('<I', opt, 56, size_image)         # SizeOfImage
    struct.pack_into('<I', opt, 60, HDR_SIZE)           # SizeOfHeaders
    struct.pack_into('<H', opt, 68, subsystem)          # 2=GUI 3=CUI
    struct.pack_into('<IIIIII', opt, 72,
                     0x100000, 0x1000,                  # stack res/com
                     0x100000, 0x1000,                  # heap res/com
                     0, 16)                             # ldrflags, #dirs
    # dir 1 = import, dir 12 = IAT
    first_iat = min(e[3] for e in entries)
    struct.pack_into('<II', opt, 96 + 8, IDATA_RVA, n_desc * 20)
    if rsrc:
        struct.pack_into('<II', opt, 96 + 16, RSRC_RVA, len(rsrc))
    struct.pack_into('<II', opt, 96 + 12 * 8, first_iat,
                     str_rva - first_iat)

    def sh(name, vs, va, rawsz, rawptr, chars):
        b = bytearray(40)
        b[:len(name)] = name.encode()
        struct.pack_into('<IIIIII', b, 8, vs, va, rawsz, rawptr, 0, 0)
        struct.pack_into('<HHI', b, 32, 0, 0, chars)
        return bytes(b)

    sects = sh('.text', len(blob), TEXT_RVA, text_raw_size, HDR_SIZE,
               0x60000020) + \
            sh('.idata', idata_size, IDATA_RVA, idata_raw_size,
               idata_raw_off, 0xC0000040)
    if rsrc:
        sects += sh('.rsrc', len(rsrc), RSRC_RVA, rsrc_raw_size,
                    rsrc_raw_off, 0x40000040)

    hdrs = mz + b'\0' * (0x80 - len(mz)) + pe_sig + coff + opt + sects
    hdrs = hdrs + b'\0' * (HDR_SIZE - len(hdrs))
    out = bytes(hdrs) + bytes(blob) + b'\0' * (text_raw_size - len(blob)) \
          + bytes(idata) + b'\0' * (idata_raw_size - idata_size) \
          + bytes(rsrc) + b'\0' * (rsrc_raw_size - len(rsrc))
    open(dst, 'wb').write(out)
    print('wrote %s (%d bytes, %d imports, rsrc=%d)' %
          (dst, len(out), len(entries), len(rsrc)))

if __name__ == '__main__':
    build(sys.argv[1], sys.argv[2],
          int(sys.argv[3]) if len(sys.argv) > 3 else 2)
