#!/usr/bin/env python3
"""Build and benchmark primitive versus bulk rendering in disposable QEMU."""
import importlib.util
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import uuid

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import build_posix


def compile_kernel_object(name, output):
    command = [
        shutil.which("gcc"), "-m32", "-ffreestanding", "-mgeneral-regs-only",
        "-mno-80387", "-DNETWORK_ENABLED", "-I", str(ROOT),
        "-I", str(ROOT / "vendor" / "bearssl-0.6" / "inc"),
        "-c", str(ROOT / (name + ".c")), "-o", str(output),
    ]
    result = subprocess.run(command, cwd=ROOT)
    if result.returncode:
        raise RuntimeError("Failed to compile current " + name + ".c")


def main():
    output = ROOT / "nim_build" / ("render_benchmark_" + uuid.uuid4().hex[:8])
    output.mkdir(parents=True)
    with tempfile.TemporaryDirectory(prefix="gemini-renderbench-build-") as temp:
        temp_root = pathlib.Path(temp)
        build_dir, apps_dir = temp_root / "build", temp_root / "apps"
        build_dir.mkdir()
        apps_dir.mkdir()
        build_posix.BUILD = str(build_dir)
        build_posix.POSIX_DIR = str(apps_dir)
        benchmark = pathlib.Path(build_posix.build_app(str(ROOT / "tools" / "renderbench.c")))

        spec = importlib.util.spec_from_file_location(
            "elf_permissions_renderbench", ROOT / "tools" / "test_elf_permissions.py")
        harness = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(harness)
        harness.RENDERBENCH = benchmark
        harness.OUT = output

        objects = {}
        for name in ("gui", "desktop"):
            obj = output / (name + ".o")
            compile_kernel_object(name, obj)
            objects[name + ".o"] = obj

        original_run = harness.run

        def run(*args):
            values = list(args)
            if values and str(values[0]) == "ld":
                values = [objects.get(str(value), value) for value in values]
            return original_run(*values)

        harness.run = run
        print("Booting disposable kernel with current GUI/compositor sources.", flush=True)
        harness.main()

    log = (output / "serial.log").read_bytes()
    pattern = re.compile(
        rb"RENDERBENCH:(primitive|bulk) frames=(\d+) pixels=(\d+) calls=(\d+) "
        rb"ticks=(\d+) cycles=(\d+):(\d+)")
    results = {}
    for match in pattern.finditer(log):
        name, frames, pixels, calls, ticks, high, low = match.groups()
        results[name.decode("ascii")] = {
            "frames": int(frames),
            "pixels": int(pixels),
            "calls": int(calls),
            "ticks": int(ticks),
            "cycles": (int(high) << 32) | int(low),
        }

    expected_frames, expected_pixels = 16, 64 * 48
    if set(results) != {"primitive", "bulk"}:
        raise RuntimeError("Missing benchmark results; see " + str(output / "serial.log"))
    primitive, bulk = results["primitive"], results["bulk"]
    if (primitive["frames"], bulk["frames"]) != (expected_frames, expected_frames):
        raise RuntimeError("Unexpected frame counts in benchmark output")
    if primitive["pixels"] != expected_pixels or bulk["pixels"] != expected_pixels:
        raise RuntimeError("Unexpected canvas dimensions in benchmark output")
    if primitive["calls"] != expected_frames * expected_pixels or bulk["calls"] != expected_frames:
        raise RuntimeError("Unexpected syscall counts in benchmark output")
    if not primitive["cycles"] or not bulk["cycles"]:
        raise RuntimeError("Cycle counter returned zero; see " + str(output / "serial.log"))

    primitive_per_frame = primitive["cycles"] // expected_frames
    bulk_per_frame = bulk["cycles"] // expected_frames
    print("Primitive: %u frames, %u calls, %u timer ticks, %u cycles/frame" %
          (primitive["frames"], primitive["calls"], primitive["ticks"], primitive_per_frame))
    print("Bulk blit: %u frames, %u calls, %u timer ticks, %u cycles/frame" %
          (bulk["frames"], bulk["calls"], bulk["ticks"], bulk_per_frame))
    print("Relative cycle ratio (primitive/bulk): %.2fx" %
          (primitive_per_frame / bulk_per_frame if bulk_per_frame else 0.0))
    print("Serial log:", output / "serial.log")


if __name__ == "__main__":
    main()
