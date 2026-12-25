#!/usr/bin/env python3
"""Exercise buffered composition, overlapping windows and terminal input in QEMU.
Requires QEMU and Pillow. Uses a disposable disk snapshot.
"""
import os
from pathlib import Path
os.chdir(Path(__file__).resolve().parent.parent)
import subprocess,time
from PIL import Image,ImageChops
d=Path('nim_build/rendering_regression')
d.mkdir(parents=True, exist_ok=True)
serial=d/'serial.log'; serial.write_bytes(b'')
args=[os.environ.get('QEMU', r'C:\Program Files\qemu\qemu-system-x86_64.exe'),'-machine','pc,accel=tcg','-cpu','max','-vga','std','-m','512M','-drive','file=gemini-os-v6.img,format=raw,if=ide,snapshot=on','-boot','c','-serial','file:'+str(serial),'-monitor','stdio','-display','none','-netdev','user,id=net0','-device','rtl8139,netdev=net0','-no-shutdown','-no-reboot','-usb']
with (d/'monitor.log').open('wb') as f:
    p=subprocess.Popen(args,stdin=subprocess.PIPE,stdout=f,stderr=subprocess.STDOUT)
    def cmd(s):
        p.stdin.write((s+'\n').encode()); p.stdin.flush()
    def shot(n):
        path=d/(n+'.ppm')
        if path.exists(): path.unlink()
        cmd('screendump '+str(path).replace(chr(92),'/'))
        for _ in range(30):
            if path.exists() and path.stat().st_size>1000: break
            time.sleep(1)
        else: raise RuntimeError('screenshot timeout')
        Image.open(path).save(d/(n+'.png'))
    try:
        deadline=time.monotonic()+240
        while time.monotonic()<deadline and p.poll() is None:
            if b'Kernel initialization complete!' in serial.read_bytes(): break
            time.sleep(2)
        else: raise RuntimeError('boot failed')
        time.sleep(5); shot('boot')
        cmd('mouse_move -80 120'); time.sleep(1)
        cmd('mouse_move -80 120'); time.sleep(2)
        cmd('mouse_button 1'); time.sleep(1); cmd('mouse_button 0')
        time.sleep(8); shot('terminal')
        for key in ['e','c','h','o','spc','h','i','ret']:
            cmd('sendkey '+key); time.sleep(.35)
        time.sleep(5); shot('typed')
        for dx,dy in [(35,-110),(35,-110),(35,-110)]:
            cmd('mouse_move %d %d'%(dx,dy)); time.sleep(1)
        cmd('mouse_move 0 8'); time.sleep(2)
        shot('title')
        cmd('mouse_button 1'); time.sleep(1)
        cmd('mouse_move 55 35'); time.sleep(2)
        cmd('mouse_button 0'); time.sleep(4); shot('moved')
        before=Image.open(d/'typed.png').convert('RGB')
        after=Image.open(d/'moved.png').convert('RGB')
        assert before.getpixel((200,150)) != after.getpixel((200,150)), 'Window did not move'
        # Open Explorer above the terminal, then move it to expose the lower window.
        for _ in range(4):
            cmd('mouse_move -127 -127'); time.sleep(1)
        cmd('mouse_move 70 60'); time.sleep(2)
        cmd('mouse_button 1'); time.sleep(1); cmd('mouse_button 0')
        time.sleep(7); shot('overlap')
        for _ in range(4):
            cmd('mouse_move -127 -127'); time.sleep(1)
        cmd('mouse_move 70 40'); time.sleep(1)
        cmd('mouse_move 100 0'); time.sleep(2)
        shot('aim')
        cmd('mouse_button 1'); time.sleep(1)
        cmd('mouse_move 55 35'); time.sleep(2)
        cmd('mouse_button 0'); time.sleep(5); shot('overlap_moved')
        overlap=Image.open(d/'overlap.png').convert('RGB')
        moved=Image.open(d/'overlap_moved.png').convert('RGB')
        assert ImageChops.difference(after, overlap).getbbox() is not None, 'Explorer did not open'
        assert ImageChops.difference(overlap.crop((180,60,400,80)), moved.crop((180,60,400,80))).getbbox() is not None, 'Explorer title did not move'
        assert ImageChops.difference(before.crop((800,100,1000,600)), after.crop((800,100,1000,600))).getbbox() is None, 'Unchanged desktop region differs'
        data=serial.read_bytes()
        assert b'gemini-os# echo hi' in data and b'hi\n' in data, repr(data[-400:])
        assert not any(x in data for x in (b'PANIC:',b'CRASH:',b'ISR Exception:'))
        print('Desktop composition, overlapping windows and terminal input passed')
    finally:
        p.terminate()
        try: p.wait(timeout=10)
        except subprocess.TimeoutExpired: p.kill(); p.wait()
