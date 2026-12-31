#!/usr/bin/env python3
"""Build and run the host-side Gemini SDK conformance test."""
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
EXE = ROOT / ("_sdk_conformance.exe" if os.name == "nt" else "_sdk_conformance")
OBJ = ROOT / "_sdkdemo_conformance.o"
TTF_OBJ = ROOT / "_truetype_conformance.o"


def run(cmd):
    print("+", " ".join(str(x) for x in cmd))
    subprocess.run(cmd, cwd=ROOT, check=True)


def main():
    gcc = os.environ.get("CC") or shutil.which("gcc")
    if not gcc:
        print("sdk conformance: gcc not found", file=sys.stderr)
        return 1
    for artifact in (EXE, OBJ, TTF_OBJ):
        try:
            artifact.unlink()
        except FileNotFoundError:
            pass
    try:
        run([sys.executable, "tools/generate_abi.py", "--check"])
        run([sys.executable, "tools/generate_canvas_font.py", "--check"])
        run([
            gcc, "-std=c99", "-Wall", "-Wextra", "-Werror",
            "-DGEMKIT_HOST", "-Isdk/include",
            "sdk/hostmock.c", "sdk/test_conformance.c", "sdk/truetype.c",
            "-lm", "-o", str(EXE),
        ])
        run([str(EXE)])
        run([
            gcc, "-m32", "-ffreestanding", "-Wall", "-Wextra", "-Werror",
            "-Iposix", "-Isdk/include", "-c", "posix/sdkdemo.c", "-o", str(OBJ),
        ])
        run([
            gcc, "-m32", "-ffreestanding", "-nostdlib", "-fno-builtin",
            "-Wall", "-Wextra", "-Werror", "-Ilibc", "-Isdk/include",
            "-c", "sdk/truetype.c", "-o", str(TTF_OBJ),
        ])
    except subprocess.CalledProcessError as exc:
        return exc.returncode or 1
    finally:
        for artifact in (EXE, OBJ, TTF_OBJ):
            try:
                artifact.unlink()
            except FileNotFoundError:
                pass
    print("sdk conformance pipeline: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
