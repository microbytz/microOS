#!/usr/bin/env python3
"""Boot a disposable QEMU image to test ELF write protection."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parent.parent
OOM = "--oom" in sys.argv
VALIDATION = "--validation" in sys.argv
CRASH = "--crash" in sys.argv
SIGNAL = "--signal" in sys.argv
SDK = ROOT / "posix" / "SDKDEMO.ELF" if "--sdk" in sys.argv else None
NETWORK = ROOT / "posix" / "NETDIAG.ELF" if "--network" in sys.argv else None
RENDERBENCH = ROOT / "posix" / "RENDERBENCH.ELF" if "--renderbench" in sys.argv else None
CANVASDEMO = ROOT / "posix" / "CANVASDEMO.ELF" if "--canvasdemo" in sys.argv else None
COMPOSITOR_STATS = "--compositor-stats" in sys.argv
OUT = ROOT / "nim_build" / ("signal_test" if SIGNAL else "network_test" if NETWORK else "render_benchmark_test" if RENDERBENCH else "canvas_demo_test" if CANVASDEMO else "sdk_test" if SDK else "crash_recovery_test" if CRASH else
                           "syscall_validation_test" if VALIDATION else
                           "oom_recovery_test" if OOM else "elf_permissions_test")
QEMU = os.environ.get("QEMU", "C:/Program Files/qemu/qemu-system-x86_64.exe")


def run(*args):
    subprocess.run([str(arg) for arg in args], cwd=ROOT, check=True)


def make_elf(name, fault):
    flat = OUT / (name + ".bin")
    run("nasm", "-f", "bin", *(["-DFAULT"] if fault else []),
        "tools/elf_permissions_test.asm", "-o", flat)
    return wrap_elf(name, flat.read_bytes())


def wrap_elf(name, code):
    assert len(code) <= 4096
    ident = b"\x7fELF" + bytes([1, 1, 1]) + bytes(9)
    header = struct.pack("<16sHHIIIIIHHHHHH", ident, 2, 3, 1, 0x08040000,
                         52, 0, 0, 52, 32, 2, 0, 0, 0)
    # Separate RX and RW pages, with the same layout as the assembly.
    rx = struct.pack("<8I", 1, 4096, 0x08040000, 0, len(code), len(code), 5, 4096)
    rw = struct.pack("<8I", 1, 8192, 0x08041000, 0, 1, 4096, 6, 4096)
    elf = OUT / (name + ".ELF")
    elf.write_bytes((header + rx + rw).ljust(4096, b"\0") +
                    code.ljust(4096, b"\0") + b"\0")
    return elf


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    fault = make_elf("PROTECT", True)
    healthy = make_elf("WRITABLE", False)
    oom = None
    if OOM:
        flat = OUT / "OOMTEST.bin"
        run("nasm", "-f", "bin", "tools/oom_recovery_test.asm", "-o", flat)
        oom = wrap_elf("OOMTEST", flat.read_bytes())
    validation = None
    if VALIDATION:
        flat = OUT / "VALIDTEST.bin"
        run("nasm", "-f", "bin", "tools/syscall_validation_test.asm", "-o", flat)
        validation = wrap_elf("VALIDTEST", flat.read_bytes())
    crash = None
    if CRASH:
        flat = OUT / "CRASHTEST.bin"
        run("nasm", "-f", "bin", "tools/crash_recovery_test.asm", "-o", flat)
        crash = wrap_elf("CRASHTEST", flat.read_bytes())
    signal_test = None
    if SIGNAL:
        flat = OUT / "SIGFAULT.bin"
        run("nasm", "-f", "bin", "tools/signal_recursion_test.asm", "-o", flat)
        signal_test = wrap_elf("SIGFAULT", flat.read_bytes())
    swift = ROOT / "posix" / "SWIFTTEST.ELF" if "--swift" in sys.argv else None
    if swift and not swift.exists():
        raise RuntimeError("Build SWIFTTEST.ELF before using --swift")
    if SDK and not SDK.exists():
        raise RuntimeError("Build SDKDEMO.ELF before using --sdk")
    if NETWORK and not NETWORK.exists():
        raise RuntimeError("Build NETDIAG.ELF before using --network")
    if RENDERBENCH and not RENDERBENCH.exists():
        raise RuntimeError("Build RENDERBENCH.ELF before using --renderbench")
    if CANVASDEMO and not CANVASDEMO.exists():
        raise RuntimeError("Build CANVASDEMO.ELF before using --canvasdemo")
    kernel = (ROOT / "kernel.c").read_text(encoding="utf-8")
    anchor = '    // Initialize PC Speaker'
    if kernel.count(anchor) != 1:
        raise RuntimeError("Cannot locate boot test insertion point")
    launches = """
        {
            extern int gemini_exe_load_args(fs_node_t*, const char*);
            fs_node_t* apps = fs_find_child(fs_get_root(), "APPS");
            fs_node_t* protect = fs_find_child(apps, "PROTECT.ELF");
            fs_node_t* healthy = fs_find_child(apps, "WRITABLE.ELF");
            if (protect) gemini_exe_load_args(protect, 0);
            if (healthy) gemini_exe_load_args(healthy, 0);
            """
    if SIGNAL:
        launches += """
            fs_node_t* sf = fs_find_child(apps, "SIGFAULT.ELF");
            if (sf) gemini_exe_load_args(sf, 0);
        """
    if swift:
        launches += """
            fs_node_t* swift = fs_find_child(apps, "SWIFTTEST.ELF");
            if (swift) gemini_exe_load_args(swift, 0);
        """
    if SDK:
        launches += """
            fs_node_t* sdk = fs_find_child(apps, "SDKDEMO.ELF");
            if (sdk) gemini_exe_load_args(sdk, 0);
        """
    if NETWORK:
        launches += """
            fs_node_t* net = fs_find_child(apps, "NETDIAG.ELF");
            if (net) gemini_exe_load_args(net, "selftest");
        """
    if RENDERBENCH:
        launches += """
            fs_node_t* renderbench = fs_find_child(apps, "RENDERBENCH.ELF");
            if (renderbench) gemini_exe_load_args(renderbench, 0);
        """
    if CANVASDEMO:
        launches += """
            fs_node_t* canvasdemo = fs_find_child(apps, "CANVASDEMO.ELF");
            if (canvasdemo) gemini_exe_load_args(canvasdemo, 0);
        """
    if oom:
        launches += """
            fs_node_t* oom = fs_find_child(apps, "OOMTEST.ELF");
            if (oom) gemini_exe_load_args(oom, 0);
        """
    if validation:
        launches += """
            fs_node_t* valid = fs_find_child(apps, "VALIDTEST.ELF");
            if (valid) gemini_exe_load_args(valid, 0);
        """
    if crash:
        launches += """
            // Force the log to wrap before checking that recent entries survive.
            for (int i = 0; i < 20000; i++) kernel_log_append("x");
            kernel_log_append("LOGTEST:sentinel");
            const char* log = kernel_log_get();
            int n = util_strlen(log);
            if (n >= 16 && !memcmp(log + n - 16, "LOGTEST:sentinel", 16))
                serial_write_string("LOGTEST:passed\\r\\n");
            else serial_write_string("LOGTEST:FAIL\\r\\n");
            fs_node_t* supervisor = fs_find_child(apps, "CRASHTEST.ELF");
            if (supervisor) gemini_exe_load_args(supervisor, 0);
        """
    launches += "\n        }\n"
    (OUT / "kernel.c").write_text(kernel.replace(anchor, launches + anchor), encoding="utf-8")
    (OUT / "snapshot.c").write_text("""
#include "fs.h"
extern const unsigned char protect_blob[], healthy_blob[], swift_blob[], oom_blob[], valid_blob[], crash_blob[], sdk_blob[], network_blob[], signal_blob[], renderbench_blob[], canvasdemo_blob[];
void apps_restore_snapshot(void) {
    fs_node_t *root = fs_get_root();
    fs_node_t *apps = fs_find_child(root, "APPS");
    if (!apps) apps = fs_create_dir(root, "APPS");
    if (apps) {
        fs_inject_embedded_file(apps, "PROTECT.ELF", protect_blob, %d);
        fs_inject_embedded_file(apps, "WRITABLE.ELF", healthy_blob, %d);
        %s
        %s
        %s
        %s
        %s
        %s
        %s
        %s
        %s
    }
}
""" % (fault.stat().st_size, healthy.stat().st_size,
       ('fs_inject_embedded_file(apps, "SWIFTTEST.ELF", swift_blob, %d);' % swift.stat().st_size)
       if swift else "",
       ('fs_inject_embedded_file(apps, "OOMTEST.ELF", oom_blob, %d);' % oom.stat().st_size)
       if oom else "",
       ('fs_inject_embedded_file(apps, "VALIDTEST.ELF", valid_blob, %d);' % validation.stat().st_size)
       if validation else "",
       ('fs_inject_embedded_file(apps, "CRASHTEST.ELF", crash_blob, %d);' % crash.stat().st_size)
        if crash else "",
       ('fs_inject_embedded_file(apps, "SDKDEMO.ELF", sdk_blob, %d);' % SDK.stat().st_size)
       if SDK else "",
       ('fs_inject_embedded_file(apps, "NETDIAG.ELF", network_blob, %d);' % NETWORK.stat().st_size)
       if NETWORK else "",
       ('fs_inject_embedded_file(apps, "SIGFAULT.ELF", signal_blob, %d);' % signal_test.stat().st_size)
       if SIGNAL else "",
       ('fs_inject_embedded_file(apps, "RENDERBENCH.ELF", renderbench_blob, %d);'
        % RENDERBENCH.stat().st_size) if RENDERBENCH else "",
       ('fs_inject_embedded_file(apps, "CANVASDEMO.ELF", canvasdemo_blob, %d);'
        % CANVASDEMO.stat().st_size) if CANVASDEMO else ""), encoding="utf-8")
    (OUT / "blob.asm").write_text(
        'section .rodata\nglobal _protect_blob, _healthy_blob\n'
        '_protect_blob: incbin "' + fault.as_posix() + '"\n'
        '_healthy_blob: incbin "' + healthy.as_posix() + '"\n' +
        ('global _swift_blob\n_swift_blob: incbin "' + swift.as_posix() + '"\n'
         if swift else "") +
        ('global _oom_blob\n_oom_blob: incbin "' + oom.as_posix() + '"\n'
         if oom else "") +
        ('global _valid_blob\n_valid_blob: incbin "' + validation.as_posix() + '"\n'
         if validation else "") +
        ('global _crash_blob\n_crash_blob: incbin "' + crash.as_posix() + '"\n'
          if crash else "") +
         ('global _sdk_blob\n_sdk_blob: incbin "' + SDK.as_posix() + '"\n'
          if SDK else "") +
         ('global _network_blob\n_network_blob: incbin "' + NETWORK.as_posix() + '"\n'
          if NETWORK else "") +
         ('global _signal_blob\n_signal_blob: incbin "' + signal_test.as_posix() + '"\n'
          if SIGNAL else "") +
         ('global _renderbench_blob\n_renderbench_blob: incbin "' +
          RENDERBENCH.as_posix() + '"\n' if RENDERBENCH else "") +
         ('global _canvasdemo_blob\n_canvasdemo_blob: incbin "' +
          CANVASDEMO.as_posix() + '"\n' if CANVASDEMO else ""), encoding="utf-8")
    flags = ["gcc", "-m32", "-ffreestanding", "-mgeneral-regs-only", "-mno-80387",
             "-DNETWORK_ENABLED", "-I" + str(ROOT)]
    if COMPOSITOR_STATS:
        flags.append("-DGEMINI_COMPOSITOR_STATS=1")
    for name in ("kernel", "snapshot"):
        run(*flags, "-c", OUT / (name + ".c"), "-o", OUT / (name + ".o"))
    for name in ("process", "elf", "linux", "vesa", "util", "isr", "signal"):
        run(*flags, "-c", name + ".c", "-o", OUT / (name + ".o"))
    if NETWORK:
        for name in ("network", "ethernet", "http", "desktop"):
            run(*flags, "-c", name + ".c", "-o", OUT / (name + ".o"))
    if OOM:
        # Fail exactly one user page-table allocation at the second heap PDE.
        source = (ROOT / "paging.c").read_text(encoding="utf-8")
        needle = "        pt = (uint32_t*)pmm_alloc_page();"
        assert source.count(needle) == 1
        source = source.replace(needle, """
            static int injected;
            if (!injected && directory != kernel_page_directory && pd_index == 257) {
                injected = 1;
                serial_write_string("OOMTEST:injected\\r\\n");
                pt = 0;
            } else pt = (uint32_t*)pmm_alloc_page();
        """)
        (OUT / "paging.c").write_text(source, encoding="utf-8")
        run(*flags, "-c", OUT / "paging.c", "-o", OUT / "paging.o")
        # Verify the failed growth returns both frames and page tables.
        source = (ROOT / "syscall.c").read_text(encoding="utf-8")
        needle = "    uint32_t old = cur->heap_next_va;"
        assert source.count(needle) == 1
        source = source.replace(needle, needle + "\n    uint32_t free_before = pmm_free_count();")
        needle = "            paging_unmap_user_range(pd, map_from, va);"
        assert source.count(needle) == 1
        source = source.replace(needle, needle + """
            if (pmm_free_count() == free_before)
                serial_write_string("OOMTEST:rollback-clean\\r\\n");
            else serial_write_string("OOMTEST:FAIL leaked pages\\r\\n");
        """)
        (OUT / "syscall.c").write_text(source, encoding="utf-8")
        run(*flags, "-c", OUT / "syscall.c", "-o", OUT / "syscall.o")
    else:
        run(*flags, "-c", "paging.c", "-o", OUT / "paging.o")
        run(*flags, "-c", "syscall.c", "-o", OUT / "syscall.o")
    run("nasm", "-f", "win32", OUT / "blob.asm", "-o", OUT / "blob.o")
    bat = (ROOT / "build.bat").read_text(errors="replace")
    line = next(s for s in bat.splitlines() if s.startswith("ld -m i386pe -T linker.ld "))
    objs = line.split()[5:]
    objs = objs[:objs.index("-o")]
    replacements = {"kernel.o": OUT / "kernel.o", "process.o": OUT / "process.o",
                    "elf.o": OUT / "elf.o", "apps_snapshot.o": OUT / "snapshot.o",
                    "apps_snapshot_blob.o": OUT / "blob.o"}
    for name in ("paging", "syscall", "linux", "vesa", "util", "isr", "signal"):
        replacements[name + ".o"] = OUT / (name + ".o")
    if NETWORK:
        for name in ("network", "ethernet", "http", "desktop"):
            replacements[name + ".o"] = OUT / (name + ".o")
    run("ld", "-m", "i386pe", "-T", "linker.ld",
        *[replacements.get(o, o.replace("\\\\", "\\")) for o in objs],
        "-o", OUT / "kernel.tmp", "--image-base=0")
    run("objcopy", "-O", "binary", "-j", ".text", OUT / "kernel.tmp", OUT / "kernel.bin")
    sectors = ((OUT / "kernel.bin").stat().st_size + 511) // 512
    for source, output in (("stage2.asm", "stage2.bin"), ("boot.asm", "boot.bin")):
        run("nasm", "-f", "bin", "-DKERNEL_SECTORS=" + str(sectors), source, "-o", OUT / output)
    image = OUT / "test.img"
    with image.open("wb") as f:
        for name in ("boot.bin", "stage2.bin", "kernel.bin"):
            f.write((OUT / name).read_bytes())
        f.truncate(50331648)
    log = OUT / "serial.log"
    log.write_bytes(b"")
    proc = subprocess.Popen([QEMU, "-machine", "pc,accel=tcg", "-cpu", "max", "-m", "512M",
                             "-drive", "file=" + str(image) + ",format=raw,if=ide,snapshot=on",
                             "-display", "none", "-serial", "file:" + str(log),
                             "-monitor", "none", "-no-reboot", "-no-shutdown"] +
                            (["-netdev", "user,id=net0", "-device", "rtl8139,netdev=net0"]
                             if NETWORK else []), cwd=ROOT)
    try:
        deadline = time.monotonic() + 240
        while time.monotonic() < deadline and proc.poll() is None:
            data = log.read_bytes()
            compstat_done = True
            if COMPOSITOR_STATS:
                done_pos = data.find(b"RENDERBENCH:done")
                compstat_done = (done_pos >= 0 and
                                 data.count(b"COMPSTAT:frame", done_pos) >= 1)
            if any(marker in data for marker in (b"SIGFAULT:FAIL", b"NETTEST:FAIL", b"SDKDEMO:FAIL", b"RENDERBENCH:FAIL", b"CANVASDEMO:FAIL", b"ELFPROT:FAIL", b"OOMTEST:FAIL", b"VALIDTEST:FAIL",
                                                  b"CRASHTEST:FAIL", b"LOGTEST:FAIL")):
                raise RuntimeError("ELF permissions test failed; see " + str(log))
            fault = b"ISR: killing faulting user process"
            if (b"ELFPROT:healthy" in data and fault in data
                    and (not SIGNAL or (b"SIGFAULT:handler" in data and any(
                        b"CRASH: pid=" in line and b"name=SIGFAULT.ELF" in line
                        for line in data.splitlines())))
                    and (not SDK or b"SDKDEMO:passed" in data)
                    and (not RENDERBENCH or b"RENDERBENCH:done" in data)
                    and compstat_done
                    and (not CANVASDEMO or b"CANVASDEMO:passed" in data)
                    and (not NETWORK or b"NETTEST:passed" in data)
                    and (not swift or b"SWIFT:sum=55" in data)
                    and (not oom or (b"OOMTEST:injected" in data and b"OOMTEST:rollback-clean" in data
                                     and b"OOMTEST:passed" in data))
                    and (not validation or b"VALIDTEST:passed" in data)
                    and (not crash or (b"CRASHTEST:passed" in data and b"LOGTEST:passed" in data
                                       and data.count(b"CRASH: pid=") >= 13))):
                fault_line = next((line for line in data.splitlines()
                                   if fault in line and b"PROTECT.ELF" in line), b"")
                if (not fault_line or b"ELFPROT:attempt" not in data
                        or data.index(fault_line) > data.index(b"ELFPROT:healthy")):
                    raise RuntimeError("Unexpected fault or test ordering")
                print("ELF write protection and continued execution passed" +
                      ("; OOM rollback passed" if oom else "") +
                      ("; syscall validation passed" if validation else "") +
                      ("; SDK smoke test passed" if SDK else "") +
                      ("; rendering benchmark passed" if RENDERBENCH else "") +
                      ("; canvas demo passed" if CANVASDEMO else "") +
                      ("; network timeout test passed" if NETWORK else "") +
                      ("; repeated crash recovery passed" if crash else ""))
                return
            time.sleep(2)
        raise RuntimeError("Test timed out or QEMU exited; see " + str(log))
    finally:
        proc.terminate()
        proc.wait(timeout=15)


if __name__ == "__main__":
    main()
