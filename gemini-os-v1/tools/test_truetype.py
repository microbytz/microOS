#!/usr/bin/env python3
"""Boot a disposable QEMU image for scalable TrueType canvas text.

Set GEMINI_NATIVE_BOOT=1 to exercise BIOS disk loading; the default uses
QEMU kernel preloading because native boot latency is not under test.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parent.parent
TEST = ROOT / 'nim_build' / 'truetype_test'
QEMU = Path(os.environ.get('QEMU', 'C:/Program Files/qemu/qemu-system-x86_64.exe'))
sys.path.insert(0, str(ROOT / 'tools'))
import build_posix

FONT = ROOT / 'vendor' / 'dotnetanywhere' / 'dna' / 'Fonts' / 'verdana.ttf'
ARIAL_FONT = ROOT / 'vendor' / 'dotnetanywhere' / 'dna' / 'Fonts' / 'arial.ttf'
MARKERS = [
    b'TTFDEMO:loaded',
    b'TTFDEMO:ink',
    b'TTFDEMO:compose',
    b'TTFDEMO:shape',
    b'TTFDEMO:cache',
    b'TTFDEMO:passed',
]


def run(args):
    print('+', subprocess.list2cmdline([str(a) for a in args]), flush=True)
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)


def serial_tail(log, count=80):
    if not log.exists():
        return ''
    return '\n'.join(log.read_bytes().decode('utf-8', 'replace').splitlines()[-count:])


def main():
    if not FONT.exists() or not ARIAL_FONT.exists():
        raise SystemExit('Trusted test font missing: ' + str(FONT))
    TEST.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='gemini-ttf-qemu-build-') as temp:
        temp_root = Path(temp)
        build_dir = temp_root / 'build'
        app_dir = temp_root / 'apps'
        build_dir.mkdir()
        app_dir.mkdir()
        build_posix.BUILD = str(build_dir)
        build_posix.POSIX_DIR = str(app_dir)
        demo = Path(build_posix.build_app(str(ROOT / 'tools' / 'ttfdemo.c')))
        stable_demo = TEST / 'TTFDEMO.ELF'
        stable_demo.write_bytes(demo.read_bytes())
        files = [('TTFDEMO.ELF', demo), ('VERDANA.TTF', FONT),
                 ('ARIAL.TTF', ARIAL_FONT)]

        kernel = (ROOT / 'kernel.c').read_text(encoding='utf-8', errors='replace')
        anchor = '    serial_write_string("FS ok\\r\\n");\n'
        if kernel.count(anchor) != 1:
            raise SystemExit('Cannot locate filesystem-ready insertion point.')
        insertion = anchor + """    {
        extern int gemini_exe_is_valid(fs_node_t*);
        extern int gemini_exe_load_args(fs_node_t*, const char*);
        fs_node_t* root = fs_get_root();
        fs_node_t* apps = root ? fs_find_child(root, "APPS") : 0;
        if (!apps) serial_write_string("TTFTEST: no /APPS\\r\\n");
        else {
            fs_node_t* n = fs_find_child(apps, "TTFDEMO.ELF");
            if (n && gemini_exe_is_valid(n)) gemini_exe_load_args(n, 0);
            else serial_write_string("TTFTEST: missing TTFDEMO.ELF\\r\\n");
        }
    }
"""
        kernel = kernel.replace(anchor, insertion)
        (TEST / 'kernel.c').write_text(kernel, encoding='utf-8')

        decls = []
        injects = []
        asm = ['section .rodata']
        for index, (name, path) in enumerate(files):
            sym = 'ttf_blob_%d' % index
            decls.append('extern const unsigned char %s[];' % sym)
            injects.append('    if (apps) fs_inject_file(apps, "%s", %s, %d);' %
                           (name, sym, path.stat().st_size))
            asm.append('global _%s' % sym)
            asm.append('_%s: incbin "%s"' % (sym, path.as_posix()))
        snapshot = """#include \"fs.h\"
%s
void apps_restore_snapshot(void) {
    fs_node_t *root = fs_get_root();
    fs_node_t *apps = fs_find_child(root, \"APPS\");
    if (!apps) apps = fs_create_dir(root, \"APPS\");
%s
}
""" % ('\n'.join(decls), '\n'.join(injects))
        (TEST / 'snapshot.c').write_text(snapshot, encoding='utf-8')
        (TEST / 'blob.asm').write_text('\n'.join(asm) + '\n', encoding='utf-8')

        flags = ['gcc', '-m32', '-ffreestanding', '-mgeneral-regs-only', '-mno-80387',
                 '-DNETWORK_ENABLED', '-I' + str(ROOT)]
        for name in ('kernel', 'snapshot'):
            run([*flags, '-c', TEST / (name + '.c'), '-o', TEST / (name + '.o')])
        run(['nasm', '-f', 'win32', TEST / 'blob.asm', '-o', TEST / 'blob.o'])

        bat = (ROOT / 'build.bat').read_text(errors='replace')
        line = next(s for s in bat.splitlines()
                    if s.startswith('ld -m i386pe -T linker.ld '))
        objs = line.split()[5:]
        objs = objs[:objs.index('-o')]
        replacements = {'kernel.o': TEST / 'kernel.o',
                        'apps_snapshot.o': TEST / 'snapshot.o',
                        'apps_snapshot_blob.o': TEST / 'blob.o'}
        run(['ld', '-m', 'i386pe', '-T', 'linker.ld',
         *[replacements.get(o, o.replace('\\\\', '\\')) for o in objs],
             '-o', TEST / 'kernel.tmp', '--image-base=0'])
        run(['objcopy', '-O', 'binary', '-j', '.text', TEST / 'kernel.tmp',
             TEST / 'kernel.bin'])
        size = (TEST / 'kernel.bin').stat().st_size
        sectors = (size + 511) // 512
        preload_kernel = not bool(os.environ.get('GEMINI_NATIVE_BOOT'))
        for source, output in [('stage2.asm', 'stage2.bin'), ('boot.asm', 'boot.bin')]:
            preloaded = ['-DKERNEL_PRELOADED=1'] if source == 'stage2.asm' and preload_kernel else []
            run(['nasm', '-f', 'bin', '-DKERNEL_SECTORS=' + str(sectors),
                 *preloaded, source, '-o', TEST / output])
        image = TEST / 'test.img'
        with image.open('wb') as output:
            for name in ('boot.bin', 'stage2.bin', 'kernel.bin'):
                output.write((TEST / name).read_bytes())
            output.truncate(50331648)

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
                if any(x in data for x in (b'CRASH:', b'ISR Exception:', b'PANIC:',
                                           b'TTFDEMO:FAIL', b'TTFTEST: missing',
                                           b'TTFTEST: no /APPS')):
                    raise SystemExit('TrueType QEMU boot failed; see ' + str(log) +
                                     '\n' + serial_tail(log))
                missing = [marker for marker in MARKERS if marker not in data]
                if not missing:
                    print('[truetype] QEMU scalable text test passed')
                    print('Serial log:', log)
                    return
                time.sleep(2)
            data = log.read_bytes() if log.exists() else b''
            missing = [marker.decode() for marker in MARKERS if marker not in data]
            raise SystemExit('TrueType QEMU test timed out; missing ' +
                             ', '.join(missing) + '. See ' + str(log) +
                             '\n' + serial_tail(log))
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=15)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait(timeout=15)


if __name__ == '__main__':
    main()
