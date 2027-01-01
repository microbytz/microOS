#!/usr/bin/env python3
"""Compile posix/nim/*.nim into Gemini ELF32 apps using Nim's C backend."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
WORKSPACE = ROOT.parent
NIM_HOME = Path(os.environ.get('NIM_HOME', str(WORKSPACE / 'nim' / 'nim-2.4.2')))
NIM = NIM_HOME / 'bin' / ('nim.exe' if os.name == 'nt' else 'nim')
SRC = ROOT / 'posix' / 'nim'
BUILD = ROOT / 'nim_build'
LIBC = ROOT / 'libc'
SDK_INCLUDE = ROOT / 'sdk' / 'include'
APP_DIR = ROOT / 'posix'


def run(args):
    print('+', subprocess.list2cmdline([str(a) for a in args]), flush=True)
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)


def build(src):
    elf = APP_DIR / (src.stem.upper() + '.ELF')
    # Include the complete local Nim source tree so imported modules rebuild too.
    deps = [Path(__file__), NIM, ROOT / 'tools' / 'posix.ld',
            *SRC.rglob('*.nim'), *SRC.rglob('*.c'), *SRC.rglob('*.h'),
            *LIBC.glob('*'), ROOT / 'sdk' / 'canvas_bridge.c',
            *SDK_INCLUDE.rglob('*.h')]
    if elf.exists() and all(p.stat().st_mtime <= elf.stat().st_mtime
                            for p in deps if p.is_file()):
        print('[nim] up to date:', elf, flush=True)
        return
    out = BUILD / src.stem
    # A new cache when source changes avoids linking obsolete generated modules.
    digest = hashlib.sha256()
    for p in [Path(__file__), *sorted(SRC.rglob('*.nim'))]:
        digest.update(str(p.relative_to(ROOT)).encode())
        digest.update(p.read_bytes())
    cache = out / ('c_' + digest.hexdigest()[:16])
    cache.mkdir(parents=True, exist_ok=True)
    run([NIM, 'c', '--compileOnly', '--os:linux', '--cpu:i386', '--mm:arc', '--threads:off',
         '--stackTrace:off', '--lineTrace:off', '-d:release', '-d:useMalloc',
         '--skipUserCfg', '--skipParentCfg', '--skipProjCfg',
         '--nimcache:' + str(cache), src])
    flags = ['-m32', '-w', '-ffreestanding', '-nostdlib', '-fno-builtin',
             '-fno-stack-protector', '-fno-stack-check', '-mno-stack-arg-probe',
             '-U_WIN32', '-UWIN32', '-U__WIN32__', '-U__MINGW32__',
             '-U__MINGW64__', '-Os', '-I' + str(LIBC), '-I' + str(NIM_HOME / 'lib'),
             '-I' + str(cache), '-I' + str(SRC), '-I' + str(SDK_INCLUDE)]
    objects = []
    for cfile in sorted(cache.glob('*.c')):
        obj = out / (cfile.name + '.o')
        run(['gcc', *flags, '-include', SRC / 'gemini_nim_compat.h',
             '-c', cfile, '-o', obj])
        objects.append(obj)
    if not objects:
        raise RuntimeError('Nim generated no C files')
    crt = out / 'crt0.o'
    sj = out / 'setjmp.o'
    libc = out / 'libc.o'
    run(['nasm', '-f', 'win32', LIBC / 'crt0.asm', '-o', crt])
    run(['nasm', '-f', 'win32', LIBC / 'setjmp.asm', '-o', sj])
    run(['gcc', *flags, '-c', LIBC / 'libc.c', '-o', libc])
    runtime = out / 'runtime.o'
    run(['gcc', *flags, '-c', SRC / 'gemini_nim_runtime.c', '-o', runtime])
    canvas_bridge = out / 'canvas_bridge.o'
    run(['gcc', *flags, '-c', ROOT / 'sdk' / 'canvas_bridge.c',
         '-o', canvas_bridge])
    link_objs = [crt, libc, sj, runtime, canvas_bridge, *objects]
    # Link the TrueType renderer only when the app uses it - it is a raw
    # object, so unconditional linking would grow every Nim app by ~48KB.
    app_text = src.read_text(encoding='utf-8', errors='replace')
    if 'Ttf' in app_text:
        truetype = out / 'truetype.o'
        run(['gcc', *flags, '-c', ROOT / 'sdk' / 'truetype.c', '-o', truetype])
        link_objs.append(truetype)
    pe = out / 'app.exe'
    run(['ld', '-m', 'i386pe', '--image-base', '0', '-T', ROOT / 'tools' / 'posix.ld',
         *link_objs, '-o', pe])
    run(['objcopy', '--strip-all', '-O', 'elf32-i386', pe, elf])
    data = elf.read_bytes()
    if data[:5] != b'\x7fELF\x01' or int.from_bytes(data[18:20], 'little') != 3:
        raise RuntimeError('Output is not ELF32 i386')
    print('[nim]', elf, flush=True)


def main():
    sources = sorted(SRC.glob('*.nim'))
    if not sources:
        return 0
    if not NIM.is_file():
        sys.exit('Nim compiler not found. Set NIM_HOME to the Nim installation directory.')
    for src in sources:
        if src.name in {'panicoverride.nim', 'gemini.nim', 'gemini_abi.nim'}:
            continue
        build(src)
    return 0


if __name__ == '__main__':
    sys.exit(main())
