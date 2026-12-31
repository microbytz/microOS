#!/usr/bin/env python3
"""Build canvas demos and benchmark full-frame and partial presentation in QEMU."""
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
        "-mno-80387", "-DNETWORK_ENABLED", "-DGEMINI_COMPOSITOR_STATS=1",
        "-I", str(ROOT),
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
        canvasdemo = pathlib.Path(build_posix.build_app(
            str(ROOT / "posix" / "canvasdemo.c")))

        spec = importlib.util.spec_from_file_location(
            "elf_permissions_renderbench", ROOT / "tools" / "test_elf_permissions.py")
        harness = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(harness)
        harness.RENDERBENCH = benchmark
        harness.CANVASDEMO = canvasdemo
        harness.OUT = output
        harness.COMPOSITOR_STATS = True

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
    for marker in (b"ATA:fast", b"gfx: bga pageflip ready", b"gfx: bga first flip",
                   b"gfx: color_depth deep=0x00000000 convert=0x00000001"):
        if marker not in log:
            raise RuntimeError("Missing boot/graphics marker " + repr(marker) +
                               "; see " + str(output / "serial.log"))
    pattern = re.compile(
        rb"RENDERBENCH:(primitive|bulk|partial-row|partial-atomic) "
        rb"frames=(\d+) pixels=(\d+) calls=(\d+) "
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
    expected_partial_pixels = 16 * 12
    expected = {
        "primitive": (expected_frames, expected_pixels, expected_frames * expected_pixels),
        "bulk": (expected_frames, expected_pixels, expected_frames),
        "partial-row": (expected_frames, expected_partial_pixels, expected_frames * 12),
        "partial-atomic": (expected_frames, expected_partial_pixels, expected_frames),
    }
    if set(results) != set(expected):
        raise RuntimeError("Missing benchmark results; see " + str(output / "serial.log"))
    for name, metric in results.items():
        if (metric["frames"], metric["pixels"], metric["calls"]) != expected[name]:
            raise RuntimeError("Unexpected workload counts for " + name)
        if not metric["cycles"]:
            raise RuntimeError("Cycle counter returned zero; see " + str(output / "serial.log"))

    def report(name, label):
        metric = results[name]
        cycles_per_frame = metric["cycles"] // metric["frames"]
        print("%s: %u frames, %u calls, %u timer ticks, %u cycles/frame" %
              (label, metric["frames"], metric["calls"], metric["ticks"],
               cycles_per_frame))
        return cycles_per_frame

    primitive = report("primitive", "Per-pixel full frame")
    bulk = report("bulk", "Bulk full frame")
    partial_rows = report("partial-row", "Padded partial rows")
    partial_atomic = report("partial-atomic", "Staged partial blit")
    print("Full-frame cycle ratio (per-pixel/bulk): %.2fx" %
          (primitive / bulk if bulk else 0.0))
    print("Partial update cycle ratio (row/staged): %.2fx" %
          (partial_rows / partial_atomic if partial_atomic else 0.0))

    stat_pattern = re.compile(
        rb"COMPSTAT:frame cycles=([0-9A-F]{16}) frames=([0-9A-F]{8}) "
        rb"regions=([0-9A-F]{8}) pixels=([0-9A-F]{8}) tick=([0-9A-F]{8})")
    start_pos = log.find(b"RENDERBENCH:start")
    done_pos = log.find(b"RENDERBENCH:done")
    if start_pos < 0 or done_pos < 0:
        raise RuntimeError("Missing renderbench phase markers; see " + str(output / "serial.log"))

    def stat_entry(match):
        cycles, frames, regions, pixels, tick = match.groups()
        return {
            "pos": match.start(),
            "cycles": int(cycles, 16),
            "frames": int(frames, 16),
            "regions": int(regions, 16),
            "pixels": int(pixels, 16),
            "tick": int(tick, 16),
        }

    stats = [stat_entry(match) for match in stat_pattern.finditer(log)]
    before = [entry for entry in stats if entry["pos"] < start_pos]
    measured = [entry for entry in stats if start_pos < entry["pos"] < done_pos]
    if not before:
        raise RuntimeError("No compositor baseline before benchmark; see " + str(output / "serial.log"))
    if not measured:
        raise RuntimeError("No compositor frames measured; see " + str(output / "serial.log"))
    baseline = before[-1]
    final = measured[-1]
    frames = final["frames"] - baseline["frames"]
    regions = final["regions"] - baseline["regions"]
    pixels = final["pixels"] - baseline["pixels"]
    ticks = (final["tick"] - baseline["tick"]) & 0xFFFFFFFF
    cycles = sum(entry["cycles"] for entry in measured)
    if not frames or not pixels or not cycles:
        raise RuntimeError("Compositor counters did not advance; see " + str(output / "serial.log"))
    bpp_match = re.search(rb"bpp=0x([0-9A-Fa-f]+)", log)
    bytes_per_pixel = ((int(bpp_match.group(1), 16) + 7) // 8) if bpp_match else 3
    copy_bytes = pixels * bytes_per_pixel
    fps = (frames * 100.0 / ticks) if ticks else 0.0
    print("End-to-end compositor (mixed demo+bench workload): "
          "%u frames in %u ticks (%.2f fps), "
          "%u cycles/frame, %.2f regions/frame, %.1f pixels/frame, "
          "%u presentation bytes copied" %
          (frames, ticks, fps, cycles // frames,
           regions / frames, pixels / frames, copy_bytes))
    print("Serial log:", output / "serial.log")


if __name__ == "__main__":
    main()
