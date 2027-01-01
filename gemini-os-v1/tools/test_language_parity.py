#!/usr/bin/env python3
"""Boot a disposable QEMU image for the Milestone 2 language GUI parity demos.

The normal application self-test burst is left disabled. This harness injects
only the runtime executables and payload scripts needed for the six parity
apps, then launches them immediately after filesystem initialization. The
harness exercises the native disk-boot path by default; set
GEMINI_PRELOAD_KERNEL=1 only when boot latency is not under test.
"""
import os
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parent.parent
TEST = ROOT / 'nim_build' / 'language_parity_test'
APP_DIR = ROOT / 'posix'
QEMU = Path(os.environ.get('QEMU', 'C:/Program Files/qemu/qemu-system-x86_64.exe'))

DIRECT = [
    'RUSTGFX.ELF',
    'NIMGFX.ELF',
    'SWIFTGFX.ELF',
    'WASM.ELF',
    'LUA.ELF',
    'PHP.ELF',
]
PAYLOADS = [
    ('GOGFX.WASM', ROOT / 'posix' / 'GOGFX.WASM'),
    ('GEMCANVAS.LUA', ROOT / 'posix' / 'gemcanvas.lua'),
    ('GEMCANVAS.PHP', ROOT / 'posix' / 'gemcanvas.php'),
    ('GEMCANVASFONT.LUA', ROOT / 'posix' / 'gemcanvasfont.lua'),
    ('GEMCANVASFONT.PHP', ROOT / 'posix' / 'gemcanvasfont.php'),
    ('LUAGFX.LUA', ROOT / 'posix' / 'luagfx.lua'),
    ('PHPGFX.PHP', ROOT / 'posix' / 'phpgfx.php'),
    ('VERDANA.TTF', ROOT / 'vendor' / 'dotnetanywhere' / 'dna' / 'Fonts' / 'verdana.ttf'),
]
MARKERS = [
    b'RUSTGFX:canvas',
    b'RUSTGFX:advanced',
    b'RUSTGFX:done',
    b'RUSTGFX:ttf',
    b'NIMGFX:canvas',
    b'NIMGFX:advanced',
    b'NIMGFX:done',
    b'NIMGFX:ttf',
    b'SWIFTGFX:canvas',
    b'SWIFTGFX:advanced',
    b'SWIFTGFX:done',
    b'SWIFTGFX:ttf',
    b'GOGFX:canvas',
    b'GOGFX:advanced',
    b'GOGFX:done',
    b'GOGFX:ttf',
    b'LUAGFX:canvas',
    b'LUAGFX:advanced',
    b'LUAGFX:done',
    b'LUAGFX:ttf',
    b'PHPGFX:canvas',
    b'PHPGFX:advanced',
    b'PHPGFX:done',
    b'PHPGFX:ttf',
]


def run(args):
    print('+', subprocess.list2cmdline([str(a) for a in args]), flush=True)
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)


def launcher_lines():
    def direct(name):
        return '''            {
                fs_node_t* n = fs_find_child(apps, "%s");
                if (n && gemini_exe_is_valid(n)) gemini_exe_load_args(n, 0);
                else serial_write_string("PARITY: missing %s\\r\\n");
            }''' % (name, name)
    def runtime(elf, arg):
        return '''            {
                fs_node_t* n = fs_find_child(apps, "%s");
                if (n && gemini_exe_is_valid(n)) gemini_exe_load_args(n, "%s");
                else serial_write_string("PARITY: missing %s\\r\\n");
            }''' % (elf, arg, elf)
    return '\n'.join([
        direct('RUSTGFX.ELF'),
        direct('NIMGFX.ELF'),
        direct('SWIFTGFX.ELF'),
        runtime('WASM.ELF', '/APPS/GOGFX.WASM'),
        runtime('LUA.ELF', '/APPS/LUAGFX.LUA'),
        runtime('PHP.ELF', '/APPS/PHPGFX.PHP'),
    ])


def main():
    TEST.mkdir(parents=True, exist_ok=True)
    files = [(name, APP_DIR / name) for name in DIRECT] + PAYLOADS
    missing = [str(path) for _name, path in files if not path.exists()]
    if missing:
        raise SystemExit('Build the parity applications first: ' + ', '.join(missing))

    kernel = (ROOT / 'kernel.c').read_text(encoding='utf-8', errors='replace')
    anchor = '    serial_write_string("FS ok\\r\\n");\n'
    if kernel.count(anchor) != 1:
        raise SystemExit('Cannot locate filesystem-ready insertion point.')
    insertion = anchor + '''    {
        extern int gemini_exe_is_valid(fs_node_t*);
        extern int gemini_exe_load_args(fs_node_t*, const char*);
        fs_node_t* root = fs_get_root();
        fs_node_t* apps = root ? fs_find_child(root, "APPS") : 0;
        if (!apps) serial_write_string("PARITY: no /APPS\\r\\n");
        else {
%s
        }
    }
''' % launcher_lines()
    kernel = kernel.replace(anchor, insertion)
    (TEST / 'kernel.c').write_text(kernel, encoding='utf-8')

    decls = []
    injects = []
    asm = ['section .rodata']
    for index, (name, path) in enumerate(files):
        sym = 'parity_blob_%d' % index
        decls.append('extern const unsigned char %s[];' % sym)
        injects.append('    if (apps) fs_inject_file(apps, "%s", %s, %d);' %
                       (name, sym, path.stat().st_size))
        asm.append('global _%s' % sym)
        asm.append('_%s: incbin "%s"' % (sym, path.as_posix()))
    snapshot = '''#include "fs.h"
%s
void apps_restore_snapshot(void) {
    fs_node_t *root = fs_get_root();
    fs_node_t *apps = fs_find_child(root, "APPS");
    if (!apps) apps = fs_create_dir(root, "APPS");
%s
}
''' % ('\n'.join(decls), '\n'.join(injects))
    (TEST / 'snapshot.c').write_text(snapshot, encoding='utf-8')
    (TEST / 'blob.asm').write_text('\n'.join(asm) + '\n', encoding='utf-8')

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
    preload_kernel = bool(os.environ.get('GEMINI_PRELOAD_KERNEL'))
    for source, fmt, output in [('stage2.asm', 'bin', 'stage2.bin'), ('boot.asm', 'bin', 'boot.bin')]:
        preloaded = ['-DKERNEL_PRELOADED=1'] if source == 'stage2.asm' and preload_kernel else []
        run(['nasm', '-f', fmt, '-DKERNEL_SECTORS=' + str(sectors), *preloaded,
             source, '-o', TEST / output])
    image = TEST / 'test.img'
    with image.open('wb') as f:
        for name in ('boot.bin', 'stage2.bin', 'kernel.bin'):
            f.write((TEST / name).read_bytes())
        f.truncate(50331648)

    log = TEST / 'serial.log'
    log.write_bytes(b'')
    qemu_args = [str(QEMU), '-machine', 'pc,accel=tcg', '-cpu', 'max', '-m', '512M']
    if preload_kernel:
        qemu_args += ['-device', 'loader,file=' + str(TEST / 'kernel.bin') + ',addr=0x200000']
    qemu_args += ['-drive', 'file=' + str(image) + ',format=raw,if=ide,snapshot=on',
                  '-display', 'none', '-serial', 'file:' + str(log),
                  '-monitor', 'none', '-no-reboot', '-no-shutdown']
    proc = subprocess.Popen(qemu_args, cwd=ROOT)
    try:
        deadline = time.monotonic() + 240
        while time.monotonic() < deadline and proc.poll() is None:
            data = log.read_bytes()
            if any(x in data for x in (b'CRASH:', b'ISR Exception:', b'PANIC:')):
                raise SystemExit('Fault during language parity boot; see ' + str(log))
            missing = [marker for marker in MARKERS if marker not in data]
            if not missing:
                print('[parity] QEMU language GUI test passed')
                return
            time.sleep(2)
        data = log.read_bytes() if log.exists() else b''
        missing = [marker.decode() for marker in MARKERS if marker not in data]
        raise SystemExit('Language parity timed out; missing ' + ', '.join(missing) +
                         '. See ' + str(log))
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=15)


if __name__ == '__main__':
    main()
