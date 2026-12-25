#!/usr/bin/env python3
"""QEMU smoke test for Start search and desktop accessibility settings."""
from pathlib import Path
import os
import shutil
import subprocess
import time
from PIL import Image, ImageChops

root = Path(__file__).resolve().parent.parent
out = root / "nim_build" / "polish_regression"
out.mkdir(parents=True, exist_ok=True)
serial = out / "serial.log"
serial.write_bytes(b"")
qemu = os.environ.get("QEMU", r"C:\Program Files\qemu\qemu-system-x86_64.exe")
disk = out / "test_disk.img"
shutil.copyfile(root / "gemini-os-v6.img", disk)
with (out / "monitor.log").open("wb") as log:
    command = [qemu, "-machine", "pc,accel=tcg", "-cpu", "max", "-vga", "std",
         "-m", "512M", "-drive", f"file={disk},format=raw,if=ide",
         "-boot", "c", "-serial", "file:" + str(serial), "-monitor", "stdio",
         "-display", "none", "-netdev", "user,id=net0", "-device", "rtl8139,netdev=net0",
         "-no-reboot", "-no-shutdown", "-usb"]
    proc = subprocess.Popen(command,
        cwd=root, stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT)
    def monitor(command):
        proc.stdin.write((command + "\n").encode())
        proc.stdin.flush()
    def shot(name):
        path = out / (name + ".ppm")
        path.unlink(missing_ok=True)
        monitor("screendump " + path.relative_to(root).as_posix())
        for _ in range(60):
            if path.exists() and path.stat().st_size > 1000:
                time.sleep(1)
                with Image.open(path) as image:
                    result = image.convert("RGB")
                result.save(out / (name + ".png"))
                return result
            time.sleep(1)
        raise RuntimeError("Screenshot timeout")
    def move_to(x, y):
        for _ in range(8):
            monitor("mouse_move -127 -127")
            time.sleep(.3)
        dx, dy = round(x / 1.8), round(y / 1.8)
        while dx or dy:
            a, b = min(dx, 100), min(dy, 100)
            monitor(f"mouse_move {a} {b}")
            dx -= a
            dy -= b
            time.sleep(.6)
        time.sleep(2)
    def click():
        monitor("mouse_button 1")
        time.sleep(1)
        monitor("mouse_button 0")
        time.sleep(3)
    try:
        deadline = time.monotonic() + 600
        while time.monotonic() < deadline and proc.poll() is None:
            if b"Kernel initialization complete!" in serial.read_bytes():
                break
            time.sleep(2)
        else:
            raise RuntimeError("Boot timeout")
        time.sleep(10)
        desktop = shot("desktop")
        monitor("sendkey ctrl-esc")
        time.sleep(3)
        start = shot("start")
        assert ImageChops.difference(desktop, start).getbbox(), "Start did not open"
        for key in "settings":
            monitor("sendkey " + key)
            time.sleep(.4)
        time.sleep(2)
        shot("search")
        monitor("sendkey ret")
        time.sleep(5)
        settings = shot("settings")
        assert ImageChops.difference(start, settings).getbbox(), "Settings did not launch"
        move_to(565, 180)
        click()
        appearance = shot("appearance")
        assert ImageChops.difference(settings, appearance).getbbox(), "Desktop tab did not open"
        move_to(410, 307)
        click()
        contrast = shot("contrast")
        assert contrast.getpixel((300, 105)) == (255, 255, 0), "Contrast did not change"
        assert contrast.getpixel((696, 625)) != appearance.getpixel((696, 625)), "Toast missing"
        data = serial.read_bytes()
        assert not any(x in data for x in (b"CRASH:", b"PANIC:", b"ISR Exception:"))
        proc.terminate()
        proc.wait(timeout=15)
        serial.write_bytes(b"")
        proc = subprocess.Popen(command, cwd=root, stdin=subprocess.PIPE,
                                stdout=log, stderr=subprocess.STDOUT)
        deadline = time.monotonic() + 600
        while time.monotonic() < deadline and proc.poll() is None:
            if b"Kernel initialization complete!" in serial.read_bytes():
                break
            time.sleep(2)
        else:
            raise RuntimeError("Second boot timed out")
        assert b"FS: restored from disk" in serial.read_bytes(), "Disk was not restored"
        time.sleep(8)
        monitor("sendkey ctrl-esc")
        time.sleep(2)
        for key in "settings":
            monitor("sendkey " + key)
            time.sleep(.4)
        monitor("sendkey ret")
        time.sleep(5)
        restored = shot("restored_contrast")
        assert restored.getpixel((300, 105)) == (255, 255, 0), "Preferences were not restored"
        monitor("sendkey ctrl-alt-left")
        time.sleep(5)
        snapped = shot("snapped")
        assert snapped.getpixel((300, 5)) == (255, 255, 0), "Keyboard snap failed"
        monitor("sendkey ctrl-esc")
        time.sleep(2)
        for key in "file":
            monitor("sendkey " + key)
            time.sleep(.4)
        monitor("sendkey ret")
        time.sleep(5)
        explorer = shot("explorer")
        monitor("sendkey down")
        time.sleep(2)
        monitor("sendkey shift-f10")
        time.sleep(3)
        context = shot("context")
        assert ImageChops.difference(explorer, context).getbbox(), "Context menu did not open"
        monitor("sendkey ctrl-shift-n")
        time.sleep(3)
        center = shot("notifications")
        assert center.getpixel((700, 500)) != context.getpixel((700, 500)), "Notification center did not open"
        print("Desktop polish smoke test passed", flush=True)
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
        disk.unlink(missing_ok=True)
