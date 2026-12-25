#!/usr/bin/env python3
"""Boot a disposable language smoke-test image using objects from a prior OS build.

Pass --forth, --psh or --swift to test another language instead of Nim.
"""
import os
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parent.parent
FORTH = '--forth' in sys.argv[1:]
PSH = '--psh' in sys.argv[1:]
SWIFT = '--swift' in sys.argv[1:]
TEST = ROOT / 'nim_build' / ('swift_boot_test' if SWIFT else 'psh_boot_test' if PSH else 'forth_boot_test' if FORTH else 'boot_test')
QEMU = Path(os.environ.get('QEMU', 'C:/Program Files/qemu/qemu-system-x86_64.exe'))


def run(args):
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)


def main():
    TEST.mkdir(parents=True, exist_ok=True)
    elf = ROOT / 'posix' / ('SWIFTTEST.ELF' if SWIFT else 'PSH.ELF' if PSH else 'FORTH.ELF' if FORTH else 'NIMTEST.ELF')
    if not elf.exists():
        raise SystemExit('Run build_nim.py and build the OS first.')
    kernel = (ROOT / 'kernel.c').read_text(encoding='utf-8', errors='replace')
    anchor = 'fs_node_t* rs = fs_find_child(apps, "RUSTTEST.ELF");'
    if kernel.count(anchor) != 1:
        raise SystemExit('Cannot locate boot test insertion point.')
    name = elf.name
    script = 'PSDEMO.PS1' if PSH else 'FORTHTST.TXT' if FORTH else ''
    arg = '"/APPS/' + script + '"' if script else '0'
    kernel = kernel.replace(anchor, f'''fs_node_t* nt = fs_find_child(apps, "{name}");
            if (nt && gemini_exe_is_valid(nt)) gemini_exe_load_args(nt, {arg});
            ''' + anchor)
    (TEST / 'kernel.c').write_text(kernel, encoding='utf-8')
    extra_decl = 'extern const unsigned char test_blob[];' if script else ''
    extra_inject = (f'if (apps) fs_inject_file(apps, "{script}", test_blob, '
                    f'{(ROOT / "posix" / script).stat().st_size});') if script else ''
    (TEST / 'snapshot.c').write_text('''#include "fs.h"
extern const unsigned char nim_blob[];
%s
void apps_restore_snapshot(void) {
    fs_node_t *root = fs_get_root();
    fs_node_t *apps = fs_find_child(root, "APPS");
    if (!apps) apps = fs_create_dir(root, "APPS");
    if (apps) fs_inject_file(apps, "%s", nim_blob, %d);
    %s
}
''' % (extra_decl, name, elf.stat().st_size, extra_inject), encoding='utf-8')
    blob = 'section .rodata\nglobal _nim_blob\n_nim_blob: incbin "' + elf.as_posix() + '"\n'
    if script:
        blob += 'global _test_blob\n_test_blob: incbin "' + (ROOT / 'posix' / script).as_posix() + '"\n'
    (TEST / 'blob.asm').write_text(blob, encoding='utf-8')
    flags = ['gcc', '-m32', '-ffreestanding', '-mgeneral-regs-only', '-mno-80387',
             '-DNETWORK_ENABLED', '-I' + str(ROOT)]
    for name in ('kernel', 'snapshot'):
        run([*flags, '-c', TEST / (name + '.c'), '-o', TEST / (name + '.o')])
    run(['nasm', '-f', 'win32', TEST / 'blob.asm', '-o', TEST / 'blob.o'])
    bat = (ROOT / 'build.bat').read_text(errors='replace')
    line = next(s for s in bat.splitlines() if s.startswith('ld -m i386pe -T linker.ld '))
    objs = line.split()[5:]
    objs = objs[:objs.index('-o')]
    replacements = {'kernel.o': TEST / 'kernel.o', 'apps_snapshot.o': TEST / 'snapshot.o',
                    'apps_snapshot_blob.o': TEST / 'blob.o'}
    run(['ld', '-m', 'i386pe', '-T', 'linker.ld',
         *[replacements.get(o, o.replace('\\\\', '\\')) for o in objs],
         '-o', TEST / 'kernel.tmp', '--image-base=0'])
    run(['objcopy', '-O', 'binary', '-j', '.text', TEST / 'kernel.tmp', TEST / 'kernel.bin'])
    size = (TEST / 'kernel.bin').stat().st_size
    sectors = (size + 511) // 512
    for source, fmt, output in [('stage2.asm', 'bin', 'stage2.bin'), ('boot.asm', 'bin', 'boot.bin')]:
        run(['nasm', '-f', fmt, '-DKERNEL_SECTORS=' + str(sectors), source, '-o', TEST / output])
    image = TEST / 'test.img'
    with image.open('wb') as f:
        for name in ('boot.bin', 'stage2.bin', 'kernel.bin'):
            f.write((TEST / name).read_bytes())
        f.truncate(50331648)
    log = TEST / 'serial.log'
    log.write_bytes(b'')
    proc = subprocess.Popen([str(QEMU), '-machine', 'pc,accel=tcg', '-cpu', 'max',
                             '-m', '512M', '-drive', 'file=' + str(image) + ',format=raw,if=ide,snapshot=on',
                             '-display', 'none', '-serial', 'file:' + str(log),
                             '-monitor', 'none', '-no-reboot', '-no-shutdown'], cwd=ROOT)
    try:
        deadline = time.monotonic() + 240
        while time.monotonic() < deadline and proc.poll() is None:
            data = log.read_bytes()
            if (b'SWIFT:sum=55' if SWIFT else b'PSH:done' if PSH else b'FORTH:done' if FORTH else b'NIM:done') in data:
                markers = (b'SWIFT:sum=55',) if SWIFT else (b'PSH:hello', b'alpha', b'beta', b'gamma', b'Count: 3',
                           b'PSDEMO.PS1', b'Gemini PSH preview') if PSH else (b'FORTH:hello', b'FORTH:square=49', b'FORTH:abs=12',
                           b'FORTH:counter=5', b'FORTH:window=ok',
                           b'FORTH:beep=done') if FORTH else (b'NIM:hello', b'NIM:arith:42 14', b'NIM:fib20=6765',
                               b'NIM:gcd(1071,462)=21', b'NIM:str:hello len=5',
                               b'NIM:seq=9', b'NIM:exception=expected',
                               b'NIM:file=nim file works')
                for marker in markers:
                    if marker not in data:
                        raise SystemExit('Missing expected output: ' + repr(marker))
                print('[swift]' if SWIFT else '[psh]' if PSH else '[forth]' if FORTH else '[nim]', 'QEMU smoke test passed')
                return
            time.sleep(2)
        raise SystemExit('Nim smoke test timed out or QEMU exited. See ' + str(log))
    finally:
        proc.terminate()
        proc.wait(timeout=15)


if __name__ == '__main__':
    main()
