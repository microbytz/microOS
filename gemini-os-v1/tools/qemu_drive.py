#!/usr/bin/env python3
"""QEMU monitor automation for Gemini OS testing.

Connects to QEMU's HMP monitor over TCP and provides:
  type_text(s)  — sendkey per character (PS/2)
  click(x, y)   — absolute click via clamp-to-corner + relative move
  dump(name)    — screendump to PPM, converted to PNG

Usage:
  python tools/qemu_drive.py term-test
  python tools/qemu_drive.py browser-test
"""
import os
import socket
import sys
import time
import zlib

MON = ('127.0.0.1', 4444)
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHOTS = os.path.join(ROOT, 'posix_build')
SERIAL_LOG = os.path.join(ROOT, 'serial_drive.log')


def mon(cmd, wait=0.12):
    s = socket.create_connection(MON, 3)
    s.sendall((cmd + '\n').encode())
    time.sleep(wait)
    try:
        s.recv(65536)
    except OSError:
        pass
    s.close()


KEYS = {
    ' ': 'spc', '/': 'slash', '.': 'dot', '-': 'minus', ',': 'comma',
    ';': 'semicolon', '=': 'equal', "'": 'apostrophe', '\\': 'backslash',
    '[': 'bracket_left', ']': 'bracket_right', '`': 'grave_accent',
}
SHIFT_KEYS = {
    ':': 'shift-semicolon', '_': 'shift-minus', '!': 'shift-1',
    '?': 'shift-slash', '"': 'shift-apostrophe', '(': 'shift-9',
    ')': 'shift-0', '*': 'shift-8', '+': 'shift-equal', '<': 'shift-comma',
    '>': 'shift-dot', '|': 'shift-backslash', '%': 'shift-5',
}


def key_for(ch):
    if ch.isupper():
        return 'shift-' + ch.lower()
    if ch.islower() or ch.isdigit():
        return ch
    if ch in KEYS:
        return KEYS[ch]
    if ch in SHIFT_KEYS:
        return SHIFT_KEYS[ch]
    return None


def type_text(text, delay=0.09):
    for ch in text:
        k = key_for(ch)
        if k:
            mon('sendkey ' + k, wait=0)
        time.sleep(delay)


def press(key):
    mon('sendkey ' + key, wait=0)
    time.sleep(0.15)


def type_line(text):
    type_text(text)
    press('ret')


def click(x, y):
    # PS/2 mouse is relative-only: clamp to top-left corner first, then
    # move by the absolute offset.
    mon('mouse_move -2048 -2048', wait=0.1)
    mon('mouse_move %d %d' % (x, y), wait=0.1)
    mon('mouse_button 1', wait=0.08)
    mon('mouse_button 0', wait=0.15)


def ppm_to_png(ppm_path, png_path):
    with open(ppm_path, 'rb') as f:
        data = f.read()
    # P6 header: magic, w, h, maxval
    parts = data.split(None, 4)
    assert parts[0] == b'P6', 'not a P6 ppm'
    w, h = int(parts[1]), int(parts[2])
    raster = parts[4]
    stride = w * 3 + 1
    raw = b''.join(b'\x00' + raster[y * w * 3:(y + 1) * w * 3]
                   for y in range(h))
    def chunk(tag, payload):
        c = tag + payload
        return (len(payload).to_bytes(4, 'big') + c +
                zlib.crc32(c).to_bytes(4, 'big'))
    png = (b'\x89PNG\r\n\x1a\n' +
           chunk(b'IHDR', w.to_bytes(4, 'big') + h.to_bytes(4, 'big') +
                 b'\x08\x02\x00\x00\x00') +
           chunk(b'IDAT', zlib.compress(raw, 6)) +
           chunk(b'IEND', b''))
    with open(png_path, 'wb') as f:
        f.write(png)
    return png_path


def dump(name):
    # screendump target must be space-free (HMP splits unquoted args, and
    # the workspace path contains a space).
    tmpdir = 'C:/Temp/gshots'
    os.makedirs(tmpdir, exist_ok=True)
    ppm = os.path.join(tmpdir, name + '.ppm')
    if os.path.exists(ppm):
        os.remove(ppm)
    mon('screendump %s' % ppm, wait=0.4)
    want = None
    for _ in range(60):
        if os.path.exists(ppm):
            sz = os.path.getsize(ppm)
            if want is None and sz > 32:
                hdr = open(ppm, 'rb').read(32).split(None, 4)
                if hdr[0] == b'P6':
                    want = int(hdr[1]) * int(hdr[2]) * 3 + len(hdr[0]) + \
                        len(hdr[1]) + len(hdr[2]) + len(hdr[3]) + 4
            if want and sz >= want:
                break
        time.sleep(0.25)
    png = ppm_to_png(ppm, os.path.join(SHOTS, name + '.png'))
    print('shot:', png)


def wait_boot(timeout=180):
    print('waiting for desktop boot marker in serial log...')
    t0 = time.time()
    while time.time() - t0 < timeout:
        try:
            if 'Kernel initialization complete!' in open(SERIAL_LOG, 'rb').read().decode('ascii', 'replace'):
                print('desktop up after %.0fs' % (time.time() - t0))
                time.sleep(4)
                return True
        except OSError:
            pass
        time.sleep(1)
    print('boot marker never appeared')
    return False


def scenario_term_test():
    if not wait_boot():
        return
    dump('01_desktop')
    click(118, 722)         # taskbar terminal button
    time.sleep(1.5)
    type_line('run QJS.ELF -o /TMP/Q.OUT /APPS/KTTEST.JS')
    time.sleep(4)
    dump('02_qjs_run')
    type_line('cd TMP')
    type_line('cat Q.OUT')
    time.sleep(1)
    dump('03_cat_out')
    type_line('run QJS.ELF -e print(6*7)')
    time.sleep(2)
    dump('04_qjs_e')


def scenario_browser_test():
    if not wait_boot():
        return
    click(118, 722)         # terminal
    time.sleep(1.5)
    type_line('browse')
    time.sleep(3)
    dump('10_browser_open')
    # URL bar: browser window at (80,60), URL box rel (8,8)-(632,36);
    # content origin sits below the title bar (~26px).
    click(300, 102)
    time.sleep(0.5)
    # clear existing URL (select-all-ish): backspace hammer
    for _ in range(40):
        mon('sendkey backspace', wait=0)
        time.sleep(0.03)
    type_text('http://10.0.2.2:8000/jstest.html')
    press('ret')
    time.sleep(10)
    dump('11_jstest')


if __name__ == '__main__':
    os.makedirs(SHOTS, exist_ok=True)
    sc = sys.argv[1] if len(sys.argv) > 1 else 'term-test'
    if sc == 'term-test':
        scenario_term_test()
    elif sc == 'browser-test':
        scenario_browser_test()
    else:
        print('unknown scenario', sc)
