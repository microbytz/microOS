#!/usr/bin/env python3
"""End-to-end deep-color pipeline verification in QEMU.

Patches a disposable kernel copy to run vbe_deepcolor_hw_test() right after
graphics init. The kernel renders a high-precision 16-bit-per-channel ramp
into the real framebuffer through a synthetic x2r10g10b10 channel layout and
serial-prints raw framebuffer dwords. The host independently computes the
exact expected bit patterns and requires an exact match, which verifies the
full chain: 16-bit source precision -> correct rounding at 10-bit channel
width -> correct bit positions -> correct framebuffer memory layout/readback.
Physical scanout at 10 bits is the only remaining hardware-dependent step;
no QEMU device exposes deep-color formats (virtio-gpu has none even in its
spec, stdvga/bochs are 8-bit only).
"""
import os
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parent.parent
TEST = ROOT / 'nim_build' / 'deepcolor_test'
QEMU = Path(os.environ.get('QEMU', 'C:/Program Files/qemu/qemu-system-x86_64.exe'))

PROBES = [0, 64, 128, 192, 255]


def expected_ramp(x, w=256):
    r16 = x * 65535 // (w - 1)
    code = (r16 * 1023 + 32767) // 65535
    return code << 20


def scale16(value, bits):
    if bits == 0:
        return 0
    if bits >= 16:
        return value
    maxv = (1 << bits) - 1
    return (value * maxv + 32767) // 65535


def cdiv(a, b):
    """C integer division: truncation toward zero (Python // floors)."""
    q = abs(a) // abs(b)
    return q if (a < 0) == (b < 0) else -q


BAYER = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]


def dither16(value, bits, x, y):
    if bits == 0 or bits > 8:
        return value
    levels = (1 << bits) - 1
    num = BAYER[y & 3][x & 3] - 8
    off = cdiv(num * 65535, levels * 16)
    out = value + off
    return max(0, min(65535, out))


def expected_dithered_pixel(x, y):
    """Mirror of the kernel's real-mode phase-B pipeline for a constant
    r16=25828 strip at x0=0,y0=8 in an 8/8/8 mask mode at positions 16/8/0."""
    r = scale16(dither16(25828, 8, x, 8 + y), 8)
    g = scale16(dither16(0, 8, x, 8 + y), 8)
    b = scale16(dither16(0, 8, x, 8 + y), 8)
    return (r << 16) | (g << 8) | b


def run(args):
    print('+', subprocess.list2cmdline([str(a) for a in args]), flush=True)
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)


def build_test_kernel():
    TEST.mkdir(parents=True, exist_ok=True)
    kernel = (ROOT / 'kernel.c').read_text(encoding='utf-8', errors='replace')
    anchor = '        serial_write_string("Graphics ok\\r\\n");\n'
    if kernel.count(anchor) != 1:
        raise SystemExit('Cannot locate graphics-init insertion point.')
    inject = ('        { extern void vbe_deepcolor_hw_test(void); '
              'vbe_deepcolor_hw_test(); }\n')
    kernel = kernel.replace(anchor, anchor + inject)
    (TEST / 'kernel.c').write_text(kernel, encoding='utf-8')

    flags = ['gcc', '-m32', '-ffreestanding', '-mgeneral-regs-only', '-mno-80387',
             '-DNETWORK_ENABLED', '-I' + str(ROOT)]
    run([*flags, '-c', TEST / 'kernel.c', '-o', TEST / 'kernel.o'])

    # vesa.o at repo root may be stale; rebuild it from source.
    run([*flags, '-c', ROOT / 'vesa.c', '-o', TEST / 'vesa.o'])

    bat = (ROOT / 'build.bat').read_text(errors='replace')
    line = next(s for s in bat.splitlines() if s.startswith('ld -m i386pe -T linker.ld '))
    objs = line.split()[5:]
    objs = objs[:objs.index('-o')]
    replacements = {'kernel.o': TEST / 'kernel.o', 'vesa.o': TEST / 'vesa.o'}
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
    return image


def boot_and_verify(image, timeout=240):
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
                raise SystemExit('Fault during deep-color test boot:\n' + tail)
            if b'DEEPCOLOR: readback-done' in data:
                break
            time.sleep(2)
        data = log.read_bytes()
        text = data.decode('utf-8', 'replace')
        if b'DEEPCOLOR: readback-done' not in data:
            print('--- serial tail ---')
            print(text[-3000:])
            print('FAIL: test never completed')
            return False

        ok = True
        probes_seen = {}
        dither_seen = {}
        for l in text.splitlines():
            if l.startswith('DEEPCOLOR: x0x') and '=' in l:
                key, val = l[len('DEEPCOLOR: x'):].split('=')
                probes_seen[int(key, 16)] = int(val, 16)
            elif l.startswith('DEEPCOLOR: d0x') and '=' in l:
                key, val = l[len('DEEPCOLOR: d'):].split('=')
                dither_seen[int(key, 16)] = int(val, 16)
        for x in PROBES:
            if x not in probes_seen:
                print('FAIL: missing probe x%x' % x)
                ok = False
                continue
            raw = probes_seen[x]
            want = expected_ramp(x)
            if raw != want:
                print('FAIL: x%d raw=0x%08X expected=0x%08X' % (x, raw, want))
                ok = False
            else:
                print('ok: x%d raw=0x%08X matches high-precision expectation' % (x, raw))

        gb = next((l for l in text.splitlines() if l.startswith('DEEPCOLOR: gb=')), None)
        want_gb = (scale16(32768, 10) << 10) | scale16(65535, 10)
        if gb is None:
            print('FAIL: missing gb probe')
            ok = False
        elif int(gb.split('=')[1], 16) != want_gb:
            print('FAIL: gb raw=0x%08X expected=0x%08X' % (int(gb.split('=')[1], 16), want_gb))
            ok = False
        else:
            print('ok: gb probe raw=0x%08X matches' % want_gb)

        st = next((l for l in text.splitlines() if l.startswith('DEEPCOLOR: precision_selftest=')), None)
        if st is None or int(st.split('=')[1], 16) != 1:
            print('FAIL: precision selftest did not pass:', st)
            ok = False
        else:
            print('ok: precision selftest passed (10-bit codes survive the pipeline)')

        # phase B: ordered dithering in the real shallow mode. Byte width is
        # mode-dependent; mask the raw value to the pixel's own bytes.
        dims = next((l for l in text.splitlines() if 'bpp=0x' in l), '')
        bpp = int(dims.split('bpp=0x')[1][:8], 16) if 'bpp=0x' in dims else 0
        byte_mask = (1 << (8 * (bpp // 8))) - 1 if bpp else 0xFFFFFF
        levels = []
        for i in range(64):
            if i not in dither_seen:
                print('FAIL: missing dither probe d%x' % i)
                ok = False
                continue
            x, y = i % 16, i // 16
            raw = dither_seen[i] & byte_mask
            want = expected_dithered_pixel(x, y) & byte_mask
            if raw != want:
                print('FAIL: dither pixel (%d,%d) raw=0x%06X expected=0x%06X' % (x, y, raw, want))
                ok = False
            levels.append((raw >> 16) & 0xFF)
        if len(levels) == 64:
            distinct = sorted(set(levels))
            hi = levels.count(max(distinct))
            if len(distinct) < 2:
                print('FAIL: dither strip is uniform (levels %s) - no spatial mixing' % distinct)
                ok = False
            elif not (12 <= hi <= 52):
                print('FAIL: dither mix unbalanced: %d/64 pixels at high level' % hi)
                ok = False
            else:
                print('ok: ordered dithering mixes %d levels (%d/64 high) for a '
                      'half-quantum source - precision survives 8-bit scanout spatially'
                      % (len(distinct), hi))

        if ok:
            print('[deepcolor] PASS: 16-bit precision lands bit-exactly at 10-bit '
                  'widths and dithers correctly onto real shallow scanout')
        return ok
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=15)


if __name__ == '__main__':
    image = build_test_kernel()
    sys.exit(0 if boot_and_verify(image) else 1)
