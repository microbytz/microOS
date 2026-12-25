#!/usr/bin/env python3
"""Exercise the graphical Store through a QEMU boot and a local catalog."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

packages = os.environ.get("GEMINI_STORE_PACKAGES")
if not packages:
    raise SystemExit("Set GEMINI_STORE_PACKAGES to a signed package directory and build the OS with its publisher key.")
root = Path(__file__).resolve().parent.parent
qemu = os.environ.get("QEMU", r"C:\Program Files\qemu\qemu-system-x86_64.exe")
output = root / "nim_build" / "store_regression"
output.mkdir(parents=True, exist_ok=True)


def wait_for(path, marker, process, timeout=90):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline and process.poll() is None:
        if marker in path.read_bytes():
            return
        time.sleep(1)
    raise RuntimeError(f"Missing {marker!r} in {path}")


with tempfile.TemporaryDirectory(dir=output) as directory:
    disk = Path(directory) / "disk.img"
    with disk.open("wb") as image:
        image.write((root / "os-image.bin").read_bytes())
        image.truncate(50331648)
    serial = output / "serial.log"
    serial.write_bytes(b"")
    server_log = output / "repository.log"
    server_log.write_bytes(b"")
    with server_log.open("wb") as server_out, (output / "monitor.log").open("wb") as monitor:
        server = subprocess.Popen([sys.executable, "tools/serve_app_store.py", "--directory", packages],
                                  cwd=root, stdout=server_out, stderr=subprocess.STDOUT)
        try:
            wait_for(server_log, b"repository listening", server, 15)
            command = [qemu, "-machine", "pc,accel=tcg", "-cpu", "max", "-vga", "std",
                       "-m", "512M", "-drive", f"file={disk},format=raw,if=ide",
                       "-boot", "c", "-serial", f"file:{serial}", "-monitor", "stdio",
                       "-display", "none", "-netdev", "user,id=net0",
                       "-device", "rtl8139,netdev=net0", "-no-reboot", "-no-shutdown", "-usb"]
            vm = subprocess.Popen(command, cwd=root, stdin=subprocess.PIPE, stdout=monitor,
                                  stderr=subprocess.STDOUT)
            try:
                def send(key):
                    vm.stdin.write(f"sendkey {key}\n".encode("ascii"))
                    vm.stdin.flush()
                    time.sleep(.5)

                wait_for(serial, b"Kernel initialization complete!", vm, 600)
                send("ctrl-esc")
                for key in ("a", "p", "p", "spc", "s", "t", "o", "r", "e", "ret"):
                    send(key)
                wait_for(serial, b"APP STORE: Catalog ready.", vm)
                for key in ("h", "e", "l", "l", "o", "ret"):
                    send(key)
                wait_for(serial, b"APP STORE: App installed.", vm, 150)
                send("tab")
                send("ret")
                time.sleep(4)
                vm.stdin.write(b"screendump nim_build/store_regression/installed.ppm\n")
                vm.stdin.flush()
                time.sleep(2)
                send("ctrl-esc")
                for key in ("h", "e", "l", "l", "o", "ret"):
                    send(key)
                wait_for(serial, b"START: opening Store app HELLO.GEXE", vm)
            finally:
                vm.terminate()
                vm.wait(timeout=15)

            serial.write_bytes(b"")
            vm = subprocess.Popen(command, cwd=root, stdin=subprocess.PIPE, stdout=monitor,
                                  stderr=subprocess.STDOUT)
            try:
                wait_for(serial, b"Kernel initialization complete!", vm, 600)
                assert b"FS: restored from disk" in serial.read_bytes()
                send("ctrl-esc")
                for key in ("h", "e", "l", "l", "o", "ret"):
                    send(key)
                wait_for(serial, b"START: opening Store app HELLO.GEXE", vm)
                send("ctrl-esc")
                for key in ("a", "p", "p", "spc", "s", "t", "o", "r", "e", "ret"):
                    send(key)
                wait_for(serial, b"APP STORE: Catalog ready.", vm)
                send("tab")
                send("ctrl-d")
                send("ctrl-d")
                wait_for(serial, b"APP STORE: App removed.", vm, 150)
                assert not any(marker in serial.read_bytes() for marker in
                               (b"CRASH:", b"PANIC:", b"ISR Exception:"))
                print("App Store install, Start search, reboot persistence and removal passed.")
            finally:
                vm.terminate()
                vm.wait(timeout=15)
        finally:
            server.terminate()
            server.wait(timeout=10)
