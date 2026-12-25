#!/usr/bin/env python3
"""Compile and link both Zig apps from fresh caches without replacing shipped files."""
from pathlib import Path
import os
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent.parent
ZIG = os.environ.get("ZIG", str(ROOT.parent / "zig" / "zig.exe"))


def run(*args):
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)


def check_elf(path):
    data = path.read_bytes()
    if data[:5] != b"\x7fELF\x01" or struct.unpack_from("<H", data, 18)[0] != 3:
        raise RuntimeError("Invalid i386 ELF: " + str(path))


def main():
    if "--rebuild" in sys.argv:
        import build_posix
        for name in ("ZIGGFX", "ZIGTEST"):
            elf = build_posix.build_zig_app(str(ROOT / "posix" / "zig" / (name + ".zig")),
                                            build_posix.find_zig(), force=True)
            check_elf(Path(elf))
            print(name, "source rebuild passed", flush=True)
        return
    with tempfile.TemporaryDirectory(prefix="zig-test-", dir=ROOT) as tmp:
        out = Path(tmp)
        for name in ("ZIGGFX", "ZIGTEST"):
            obj = out / (name + ".o")
            run(ZIG, "build-obj", "-target", "x86-windows-gnu", "-mcpu=i386",
                "-O", "ReleaseSmall", "-j2", "--cache-dir", out / "cache",
                "--global-cache-dir", out / "global", ROOT / "posix" / "zig" / (name + ".zig"),
                "-femit-bin=" + str(obj))
            pe, elf = out / (name + ".exe"), out / (name + ".elf")
            run("ld", "-m", "i386pe", "--image-base", "0", "-T", "tools/posix.ld",
                ROOT / "posix_build/crt0.o", ROOT / "posix_build/libc.o",
                ROOT / "posix_build/setjmp.o", obj, "-o", pe)
            run("objcopy", "-O", "elf32-i386", pe, elf)
            check_elf(elf)
            print(name, "fresh compile and link passed", flush=True)


if __name__ == "__main__":
    main()
