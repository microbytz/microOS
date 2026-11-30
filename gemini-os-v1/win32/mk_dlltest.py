import struct, sys
sys.path.insert(0, 'win32')
import build_pe

# ---- GEMDLL.DLL — minimal real PE32 DLL -------------------------------------
# One .text section holding code + the export tables + a .reloc block.
# gem_hello returns an absolute string pointer -> exercises relocations.
IMG = 0x600000
TEXT_RVA = 0x1000

blob = bytearray()
fn_off = {}

fn_off['gem_add'] = len(blob)
blob += b'\x8B\x44\x24\x04\x03\x44\x24\x08\xC2\x08\x00'   # add; ret 8
fn_off['gem_mul'] = len(blob)
blob += b'\x8B\x44\x24\x04\x0F\xAF\x44\x24\x08\xC2\x08\x00'  # imul; ret 8
fn_off['gem_ver'] = len(blob)
blob += b'\xB8\x2A\x00\x00\x00\xC3'                     # mov eax,42; ret
fn_off['gem_hello'] = len(blob)
HELLO_IMM = len(blob) + 1                               # imm32 field offset
blob += b'\xB8' + b'\x00\x00\x00\x00' + b'\xC3'         # mov eax,<msg VA>; ret
fn_off['DllMain'] = len(blob)
blob += b'\xB8\x01\x00\x00\x00\xC2\x0C\x00'             # mov eax,1; ret 12
MSG_OFF = len(blob)
blob += b'gemdll says hi\x00'
# patch gem_hello's imm32 = VA of msg at preferred base
struct.pack_into('<I', blob, HELLO_IMM, IMG + TEXT_RVA + MSG_OFF)
while len(blob) < 0x40: blob += b'\x00'

# ---- export directory @ 0x40 ----
EXP_RVA  = TEXT_RVA + 0x40
EAT_RVA  = TEXT_RVA + 0x68
ENT_RVA  = TEXT_RVA + 0x78
EOT_RVA  = TEXT_RVA + 0x88
NM_RVA   = TEXT_RVA + 0x90       # export names
MSG_RVA  = TEXT_RVA + 0xB2       # "GEMDLL.DLL"
RELOC_RVA = TEXT_RVA + 0xC0

ord_names = ["gem_add", "gem_hello", "gem_mul", "gem_ver"]  # ordinal 0..3
funcs = [TEXT_RVA + fn_off[n] for n in ord_names]
name_rvas = []
nm_off = NM_RVA - TEXT_RVA
for n in ord_names:
    name_rvas.append(TEXT_RVA + nm_off)
    nm_off += len(n) + 1

exp = bytearray(40)
struct.pack_into('<IIHHIIIIIII', exp, 0,
                 0, 0, 0, 0,
                 MSG_RVA,              # Name -> "GEMDLL.DLL"
                 1,                    # Base (ordinal base)
                 4,                    # NumberOfFunctions
                 4,                    # NumberOfNames
                 EAT_RVA, ENT_RVA, EOT_RVA)
blob += bytes(exp)
for f in funcs: blob += struct.pack('<I', f)
for r in name_rvas: blob += struct.pack('<I', r)
for i in range(4): blob += struct.pack('<H', i)
for n in ord_names: blob += n.encode() + b'\x00'
blob += b'GEMDLL.DLL\x00'
while len(blob) < RELOC_RVA - TEXT_RVA: blob += b'\x00'

# ---- .reloc block @ 0xC0: one HIGHLOW for gem_hello's imm + pad ----
blob += struct.pack('<II', TEXT_RVA, 12)
blob += struct.pack('<HH', (3 << 12) | HELLO_IMM, 0)

SIZE_IMAGE = 0x2000
HDR = 0x200
RAW_TEXT = (len(blob) + 0x1FF) & ~0x1FF

mz = bytearray(0x40); mz[0:2] = b'MZ'; struct.pack_into('<I', mz, 0x3C, 0x80)
coff = struct.pack('<HHIIIHH', 0x14C, 1, 0, 0, 0, 0xE0,
                   0x0002 | 0x0004 | 0x0008 | 0x0100 | 0x2000)  # DLL
opt = bytearray(0xE0)
struct.pack_into('<H', opt, 0, 0x10B)
struct.pack_into('<I', opt, 16, TEXT_RVA + fn_off['DllMain'])
struct.pack_into('<I', opt, 20, TEXT_RVA)
struct.pack_into('<I', opt, 28, IMG)
struct.pack_into('<I', opt, 32, 0x1000)
struct.pack_into('<I', opt, 36, 0x200)
struct.pack_into('<HHHHHH', opt, 40, 4, 0, 0, 0, 4, 0)
struct.pack_into('<I', opt, 56, SIZE_IMAGE)
struct.pack_into('<I', opt, 60, HDR)
struct.pack_into('<H', opt, 68, 3)                     # CUI
struct.pack_into('<IIIIII', opt, 72, 0x100000, 0x1000, 0x100000, 0x1000, 0, 16)
struct.pack_into('<II', opt, 96 + 0 * 8, EXP_RVA, 40)  # dir0 = exports
struct.pack_into('<II', opt, 96 + 5 * 8, RELOC_RVA, 12)  # dir5 = relocs

def sh(name, vs, va, rawsz, rawptr, chars):
    b = bytearray(40); b[:len(name)] = name.encode()
    struct.pack_into('<IIIIII', b, 8, vs, va, rawsz, rawptr, 0, 0)
    struct.pack_into('<HHI', b, 32, 0, 0, chars)
    return bytes(b)

hdrs = bytes(mz) + b'\x00' * (0x80 - 0x40) + b'PE\x00\x00' + coff + opt + \
       sh('.text', len(blob), TEXT_RVA, RAW_TEXT, HDR, 0x60000020)
hdrs += b'\x00' * (HDR - len(hdrs))
open('posix/GEMDLL.DLL', 'wb').write(hdrs + bytes(blob) + b'\x00' * (RAW_TEXT - len(blob)))
print('wrote posix/GEMDLL.DLL offsets=%s' % fn_off)

# ---- DLLTEST.EXE — imports from gemdll.dll -----------------------------------
build_pe.IMPORTS = [
    ("gemdll.dll", ["gem_hello", "gem_ver", "gem_mul", "gem_add"]),
    ("msvcrt.dll", ["printf"]),
    ("kernel32.dll", ["ExitProcess"]),
]
build_pe.build('win32/dlltest.bin', 'posix/DLLTEST.EXE', 3)
