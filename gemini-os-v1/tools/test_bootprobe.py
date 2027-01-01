#!/usr/bin/env python3
"""Boot a single app with payloads in a disposable QEMU image (fast probe)."""
import os
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parent.parent
TEST = ROOT / 'nim_build' / 'bootprobe_test'
QEMU = Path(os.environ.get('QEMU', 'C:/Program Files/qemu/qemu-system-x86_64.exe'))


def run(args):
    print('+', subprocess.list2cmdline([str(a) for a in args]), flush=True)
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)


def boot(app_name, app_path, payloads, markers, timeout=180, args=None):
    TEST.mkdir(parents=True, exist_ok=True)
    files = [(app_name, Path(app_path))] + [(n, Path(p)) for n, p in payloads]
    kernel = (ROOT / 'kernel.c').read_text(encoding='utf-8', errors='replace')
    anchor = '    serial_write_string("FS ok\\r\\n");\n'
    if kernel.count(anchor) != 1:
        raise SystemExit('Cannot locate filesystem-ready insertion point.')
    carg = '"' + args + '"' if args else '0'
    launcher = (
        "    {\n"
        "        extern int gemini_exe_is_valid(fs_node_t*);\n"
        "        extern int gemini_exe_load_args(fs_node_t*, const char*);\n"
        "        fs_node_t* root = fs_get_root();\n"
        "        fs_node_t* apps = root ? fs_find_child(root, \"APPS\") : 0;\n"
        "        if (!apps) serial_write_string(\"PROBE: no /APPS\\r\\n\");\n"
        "        else {\n"
        "            fs_node_t* n = fs_find_child(apps, \"" + app_name + "\");\n"
        "            if (n && gemini_exe_is_valid(n)) gemini_exe_load_args(n, " + carg + ");\n"
        "            else serial_write_string(\"PROBE: missing app\\r\\n\");\n"
        "        }\n"
        "    }\n"
    )
    kernel = kernel.replace(anchor, anchor + launcher)
    (TEST / 'kernel.c').write_text(kernel, encoding='utf-8')

    decls = []
    injects = []
    asm = ['section .rodata']
    for index, (name, path) in enumerate(files):
        sym = 'probe_blob_%d' % index
        decls.append('extern const unsigned char %s[];' % sym)
        injects.append('    if (apps) fs_inject_file(apps, "%s", %s, %d);' %
                       (name, sym, path.stat().st_size))
        asm.append('global _%s' % sym)
        asm.append('_%s: incbin "%s"' % (sym, path.as_posix()))
    snapshot = (
        "#include \"fs.h\"\n"
        + "\n".join(decls) + "\n"
        + "void apps_restore_snapshot(void) {\n"
        + "    fs_node_t *root = fs_get_root();\n"
        + "    fs_node_t *apps = fs_find_child(root, \"APPS\");\n"
        + "    if (!apps) apps = fs_create_dir(root, \"APPS\");\n"
        + "\n".join(injects) + "\n"
        + "}\n"
    )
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
    for source, output in [('stage2.asm', 'stage2.bin'), ('boot.asm', 'boot.bin')]:
        run(['nasm', '-f', 'bin', '-DKERNEL_SECTORS=' + str(sectors), '-DKERNEL_PRELOADED=1',
             source, '-o', TEST / output])
    image = TEST / 'test.img'
    with image.open('wb') as f:
        for name in ('boot.bin', 'stage2.bin', 'kernel.bin'):
            f.write((TEST / name).read_bytes())
        f.truncate(50331648)

    log = TEST / 'serial.log'
    log.write_bytes(b'')
    qemu_args = [str(QEMU), '-machine', 'pc,accel=tcg', '-cpu', 'max', '-m', '512M',
                 '-device', 'loader,file=' + str(TEST / 'kernel.bin') + ',addr=0x200000',
                 '-drive', 'file=' + str(image) + ',format=raw,if=ide,snapshot=on',
                 '-display', 'none', '-serial', 'file:' + str(log),
                 '-monitor', 'none', '-no-reboot', '-no-shutdown']
    proc = subprocess.Popen(qemu_args, cwd=ROOT)
    try:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline and proc.poll() is None:
            data = log.read_bytes()
            if any(x in data for x in (b'CRASH:', b'ISR Exception:', b'PANIC:')):
                tail = data[-2000:].decode('utf-8', 'replace')
                raise SystemExit('Fault during probe boot:\n' + tail)
            missing = [m for m in markers if m not in data]
            if not missing:
                print('[probe] all markers seen')
                return True
            time.sleep(2)
        data = log.read_bytes() if log.exists() else b''
        print('--- serial tail ---')
        print(data[-3000:].decode('utf-8', 'replace'))
        missing = [m.decode() for m in markers if m not in data]
        print('[probe] missing:', ', '.join(missing) if missing else 'none')
        return False
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=15)


if __name__ == '__main__':
    font = ROOT / 'vendor' / 'dotnetanywhere' / 'dna' / 'Fonts' / 'verdana.ttf'
    ok = boot('RUSTGFX.ELF', ROOT / 'posix' / 'RUSTGFX.ELF',
              [('VERDANA.TTF', font)],
              [b'RUSTGFX:start', b'RUSTGFX:canvas', b'RUSTGFX:ttf', b'RUSTGFX:done'])
    sys.exit(0 if ok else 1)
