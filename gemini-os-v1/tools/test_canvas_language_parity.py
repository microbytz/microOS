#!/usr/bin/env python3
"""Build canvas parity demos in temporary paths and boot them together in QEMU."""
import importlib.util
from pathlib import Path
import shutil
import tempfile
import sys

ROOT = Path(__file__).resolve().parent.parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "tools"))
import build_posix


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def build_wasm_driver(build_dir, app_dir):
    wasm3_src = ROOT / "vendor" / "wasm3-0.5.0" / "source"
    excluded = {
        "m3_api_uvwasi.c", "m3_api_meta_wasi.c", "m3_api_tracer.c",
        "m3_api_libc.c", "m3_api_wasi.c",
    }
    flags = build_posix.CFLAGS + [
        "-U_WIN32", "-UWIN32", "-U__WIN32", "-U__WIN32__", "-I",
        str(wasm3_src),
    ]
    objects = []
    for source in sorted(wasm3_src.glob("*.c")):
        if source.name in excluded:
            continue
        obj = build_dir / ("wasm3_" + source.stem + ".o")
        build_posix.run(["gcc"] + flags + ["-c", str(source), "-o", str(obj)])
        objects.append(str(obj))
    archive = build_dir / "wasm3.a"
    build_posix.archive(str(archive), objects)
    build_posix.build_app(
        str(ROOT / "posix" / "wasm.c"),
        extra_cflags=["-U_WIN32", "-UWIN32", "-U__WIN32", "-U__WIN32__",
                      "-I", str(wasm3_src)],
        extra_objs=[str(archive)],
    )


def main():
    with tempfile.TemporaryDirectory(prefix="gemini-canvas-parity-") as temp:
        temp_root = Path(temp)
        app_dir = temp_root / "posix"
        build_dir = temp_root / "build"
        app_dir.mkdir()
        build_dir.mkdir()
        shutil.copytree(ROOT / "posix" / "rust", app_dir / "rust")
        shutil.copytree(ROOT / "posix" / "wasmgo", app_dir / "wasmgo")
        (temp_root / "tools").mkdir()
        shutil.copy2(ROOT / "tools" / "posix.ld", temp_root / "tools" / "posix.ld")

        build_posix.BUILD = str(build_dir)
        build_posix.POSIX_DIR = str(app_dir)
        build_wasm_driver(build_dir, app_dir)
        rust_rlib = build_posix.build_gemini_rlib()
        build_posix.build_rust_app(str(app_dir / "rust" / "rustgfx.rs"), rust_rlib)
        build_posix.build_wasmgo_app("gogfx", "gogfx")

        nim_builder = load_module("canvas_parity_nim", ROOT / "tools" / "build_nim.py")
        nim_builder.SRC = ROOT / "posix" / "nim"
        nim_builder.BUILD = temp_root / "nim_build"
        nim_builder.LIBC = ROOT / "libc"
        nim_builder.APP_DIR = app_dir
        nim_builder.build(nim_builder.SRC / "nimgfx.nim")

        swift_builder = load_module("canvas_parity_swift", ROOT / "tools" / "build_swift.py")
        swift_builder.SRC = ROOT / "posix" / "swift"
        swift_builder.BUILD = temp_root / "swift_build"
        swift_builder.APP_DIR = app_dir
        swift_builder.main()

        for name in ("LUA.ELF", "PHP.ELF"):
            shutil.copy2(ROOT / "posix" / name, app_dir / name)

        harness = load_module(
            "canvas_language_parity_harness",
            ROOT / "tools" / "test_language_parity.py")
        harness.APP_DIR = app_dir
        harness.TEST = temp_root / "qemu_test"
        harness.PAYLOADS = [
            ("GOGFX.WASM", app_dir / "GOGFX.WASM"),
            ("GEMCANVAS.LUA", ROOT / "posix" / "gemcanvas.lua"),
            ("GEMCANVAS.PHP", ROOT / "posix" / "gemcanvas.php"),
            ("GEMCANVASFONT.LUA", ROOT / "posix" / "gemcanvasfont.lua"),
            ("GEMCANVASFONT.PHP", ROOT / "posix" / "gemcanvasfont.php"),
            ("LUAGFX.LUA", ROOT / "posix" / "luagfx.lua"),
            ("PHPGFX.PHP", ROOT / "posix" / "phpgfx.php"),
            ("VERDANA.TTF", ROOT / "vendor" / "dotnetanywhere" / "dna" / "Fonts" / "verdana.ttf"),
        ]
        log_copy = ROOT / "nim_build" / "canvas_language_parity_serial.log"
        try:
            harness.main()
        except BaseException:
            log = harness.TEST / "serial.log"
            if log.exists():
                log_copy.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(log, log_copy)
                print("--- QEMU serial tail ---")
                print("\n".join(log.read_text(errors="replace").splitlines()[-100:]))
            raise
        log = harness.TEST / "serial.log"
        if log.exists():
            log_copy.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(log, log_copy)


if __name__ == "__main__":
    main()
