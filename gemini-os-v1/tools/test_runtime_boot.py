#!/usr/bin/env python3
"""Check sustained liveness of the current disk image in QEMU."""
import argparse
import os
from pathlib import Path
import subprocess
import time

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--seconds", type=int, default=180)
    args = parser.parse_args()
    root = Path(__file__).resolve().parent.parent
    out = root / "nim_build" / "runtime_boot_test"
    out.mkdir(parents=True, exist_ok=True)
    log = out / "serial.log"
    log.write_bytes(b"")
    qemu = os.environ.get("QEMU", "C:/Program Files/qemu/qemu-system-x86_64.exe")
    command = [qemu, "-machine", "pc,accel=tcg", "-cpu", "max", "-vga", "std",
               "-m", "512M", "-drive", "file=" + str(root / "gemini-os-v8.img") +
               ",format=raw,if=ide,snapshot=on", "-boot", "c", "-display", "none",
               "-serial", "file:" + str(log), "-monitor", "none", "-netdev",
               "user,id=net0", "-device", "rtl8139,netdev=net0", "-no-reboot",
               "-no-shutdown", "-usb"]
    proc = subprocess.Popen(command, cwd=root)
    start = time.monotonic()
    ready = None
    heartbeat_count = 0
    last_heartbeat = None
    try:
        while proc.poll() is None and time.monotonic() - start < 240 + args.seconds:
            data = log.read_bytes()
            if any(x in data for x in (b"CRASH:", b"ISR Exception:", b"PANIC:")):
                raise RuntimeError("Fault detected; inspect " + str(log))
            if ready is None and b"Kernel initialization complete!" in data:
                ready = time.monotonic()
            count = data.count(b"KERNEL: heartbeat")
            if count > heartbeat_count:
                heartbeat_count = count
                last_heartbeat = time.monotonic()
            if ready is not None and time.monotonic() - ready >= args.seconds:
                if heartbeat_count < 2 or time.monotonic() - last_heartbeat > 90:
                    raise RuntimeError("Kernel heartbeat stopped or is too slow; inspect " + str(log))
                print("Runtime boot passed; serial log:", log)
                return
            time.sleep(2)
        raise RuntimeError("QEMU exited or boot timed out; inspect " + str(log))
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.wait(timeout=15)

if __name__ == "__main__":
    main()
