#!/usr/bin/env python3
"""Build Embedded Swift Gemini applications with a local toolchain."""
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
WORK = ROOT.parent
SRC = ROOT / 'posix' / 'swift'
BUILD = ROOT / 'swift_build'
PROBE = WORK / 'swift-probe'
SDK_INCLUDE = ROOT / 'sdk' / 'include'
APP_DIR = ROOT / 'posix'


def main():
    candidates = list((PROBE / 'toolchain').glob('PFiles64/Swift/Toolchains/*/usr/bin/swiftc.exe'))
    swiftc = Path(os.environ['SWIFTC']) if os.environ.get('SWIFTC') else (candidates[0] if candidates else None)
    lib = Path(os.environ['SWIFT_EMBEDDED_ROOT']) if os.environ.get('SWIFT_EMBEDDED_ROOT') else (
        PROBE / 'swift-DEVELOPMENT-SNAPSHOT-2026-12-10-a-ubuntu24.04/usr/lib/swift')
    if not swiftc or not swiftc.is_file() or not (lib / 'embedded/Swift.swiftmodule/i686-unknown-none-elf.swiftmodule').is_file():
        print('[swift] Embedded toolchain unavailable. Set SWIFTC and SWIFT_EMBEDDED_ROOT; skipping.')
        return 0
    BUILD.mkdir(exist_ok=True)
    env = dict(os.environ, MIMALLOC_DISABLE_REDIRECT='1')
    def run(args):
        print('+', subprocess.list2cmdline([str(x) for x in args]), flush=True)
        subprocess.run([str(x) for x in args], cwd=ROOT, env=env, check=True)
    bindir = swiftc.parent
    runtime = BUILD / 'runtime.o'
    apps = sorted(p for p in SRC.glob('*.swift') if p.name != 'Gemini.swift')
    deps = [Path(__file__), swiftc, SRC / 'Gemini.swift', SRC / 'runtime.c',
            SRC / 'clangshim' / 'math.h',
            ROOT / 'sdk' / 'canvas_bridge.c', *SDK_INCLUDE.rglob('*.h'),
            SRC / 'gemini.ld', lib / 'embedded/Swift.swiftmodule/i686-unknown-none-elf.swiftmodule',
            lib / 'shims/module.modulemap']
    pending = [src for src in apps if not (APP_DIR / (src.stem.upper() + '.ELF')).exists()
               or max(p.stat().st_mtime for p in [src, *deps]) >
               (APP_DIR / (src.stem.upper() + '.ELF')).stat().st_mtime]
    if not pending:
        print('[swift] up to date')
        return 0
    run([bindir / 'clang.exe', '-target', 'i686-unknown-none-elf', '-ffreestanding',
         '-fno-builtin', '-fno-stack-protector', '-fno-pic', '-mstackrealign',
         '-Os', '-I', SRC / 'clangshim', '-I', SDK_INCLUDE, '-c', SRC / 'runtime.c', '-o', runtime])
    canvas_bridge = BUILD / 'canvas_bridge.o'
    run([bindir / 'clang.exe', '-target', 'i686-unknown-none-elf', '-ffreestanding',
         '-fno-builtin', '-fno-stack-protector', '-fno-pic', '-mstackrealign',
         '-Os', '-I', SRC / 'clangshim', '-I', SDK_INCLUDE, '-c', ROOT / 'sdk' / 'canvas_bridge.c',
         '-o', canvas_bridge])
    truetype_obj = BUILD / 'truetype.o'
    run([bindir / 'clang.exe', '-target', 'i686-unknown-none-elf', '-ffreestanding',
         '-fno-builtin', '-fno-stack-protector', '-fno-pic', '-mstackrealign',
         '-Os', '-I', SRC / 'clangshim', '-I', SDK_INCLUDE, '-c', ROOT / 'sdk' / 'truetype.c',
         '-o', truetype_obj])
    for src in pending:
        obj = BUILD / (src.stem + '.o')
        out = APP_DIR / (src.stem.upper() + '.ELF')
        run([swiftc, '-target', 'i686-unknown-none-elf', '-enable-experimental-feature', 'Embedded',
             '-wmo', '-parse-as-library', '-O', '-module-name', src.stem,
             '-module-cache-path', BUILD / 'module-cache', '-I', lib / 'embedded',
             '-Xcc', '-fmodule-map-file=' + str(lib / 'shims/module.modulemap'),
             '-emit-object', SRC / 'Gemini.swift', src, '-o', obj])
        # Gemini.swift is compiled into every app, so the TrueType renderer
        # must always be linked: unused references are present in the object
        # even when the app never calls them, and --gc-sections then reclaims
        # the renderer for non-users.
        link_objs = [obj, runtime, canvas_bridge, truetype_obj]
        run([bindir / 'lld.exe', '-flavor', 'gnu', '-m', 'elf_i386', '-T', SRC / 'gemini.ld',
             '--gc-sections', '--strip-all', *link_objs, '-o', out])
        print('[swift]', out.name, 'built')
    return 0


if __name__ == '__main__':
    sys.exit(main())
