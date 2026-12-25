#!/usr/bin/env python3
"""Exercise desktop effects in QEMU. Requires Pillow and QEMU."""
import argparse
import os
from pathlib import Path
import subprocess
import time
from PIL import Image, ImageChops

ROOT = Path(__file__).resolve().parent.parent
parser = argparse.ArgumentParser()
parser.add_argument('--image', default='gemini-os-v6.img')
args = parser.parse_args()
out = ROOT / 'nim_build' / 'effects_regression'
out.mkdir(parents=True, exist_ok=True)
serial = out / 'serial.log'
serial.write_bytes(b'')
qemu = os.environ.get('QEMU', r'C:\Program Files\qemu\qemu-system-x86_64.exe')
image = (ROOT / args.image).resolve()
command = [qemu, '-machine', 'pc,accel=tcg', '-cpu', 'max', '-vga', 'std', '-m', '512M',
           '-drive', f'file={image},format=raw,if=ide,snapshot=on', '-boot', 'c',
           '-serial', 'file:' + str(serial), '-monitor', 'stdio', '-display', 'none',
           '-netdev', 'user,id=net0', '-device', 'rtl8139,netdev=net0', '-no-reboot', '-no-shutdown', '-usb']
with (out / 'monitor.log').open('wb') as log:
    proc = subprocess.Popen(command, cwd=ROOT, stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT)
    def monitor(cmd):
        proc.stdin.write((cmd + '\n').encode())
        proc.stdin.flush()
    def go(x, y):
        # QEMU's relative PS/2 movement is scaled by the desktop pointer speed.
        for _ in range(8):
            monitor('mouse_move -127 -127')
            time.sleep(.3)
        dx, dy = round(x / 1.8), round(y / 1.8)
        while dx or dy:
            a, b = min(dx, 100), min(dy, 100)
            monitor(f'mouse_move {a} {b}')
            dx -= a; dy -= b
            time.sleep(.6)
        time.sleep(2)
    def click():
        monitor('mouse_button 1'); time.sleep(1)
        monitor('mouse_button 0'); time.sleep(3)
    def shot(name):
        path = out / (name + '.ppm')
        path.unlink(missing_ok=True)
        monitor('screendump ' + path.relative_to(ROOT).as_posix())
        for _ in range(40):
            if path.exists() and path.stat().st_size > 1000:
                time.sleep(.5)
                with Image.open(path) as im:
                    result = im.convert('RGB')
                result.save(out / (name + '.png'))
                return result
            time.sleep(1)
        raise RuntimeError('Screenshot timeout')
    try:
        deadline = time.monotonic() + 240
        while time.monotonic() < deadline and proc.poll() is None:
            if b'Kernel initialization complete!' in serial.read_bytes(): break
            time.sleep(2)
        else: raise RuntimeError('Boot failed')
        time.sleep(5)
        go(60, 730); click(); menu = shot('menu')
        go(100, 440); hovered = shot('menu_hover')
        assert menu.getpixel((250, 440)) != hovered.getpixel((250, 440)), 'Menu hover missing'
        click(); explorer = shot('explorer')
        go(550, 71); hover = shot('button_hover')
        assert explorer.getpixel((543, 66)) != hover.getpixel((543, 66)), 'Title button hover missing'
        click(); maximized = shot('maximized')
        assert ImageChops.difference(explorer.crop((800, 200, 950, 400)), maximized.crop((800, 200, 950, 400))).getbbox(), 'Maximize failed'
        go(990, 11); click(); restored = shot('restored')
        go(529, 71); click(); minimized = shot('minimized')
        assert ImageChops.difference(restored.crop((200, 200, 400, 350)), minimized.crop((200, 200, 400, 350))).getbbox(), 'Minimize failed'
        go(140, 730); click(); again = shot('restored_from_taskbar')
        assert ImageChops.difference(minimized.crop((200, 200, 400, 350)), again.crop((200, 200, 400, 350))).getbbox(), 'Taskbar restore failed'
        data = serial.read_bytes()
        assert not any(x in data for x in (b'CRASH:', b'PANIC:', b'ISR Exception:'))
        print('Desktop effects passed')
    finally:
        proc.terminate()
        try: proc.wait(timeout=10)
        except subprocess.TimeoutExpired: proc.kill(); proc.wait()
