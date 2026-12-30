#!/usr/bin/env python3
"""Build a disposable kernel and verify DHCP acquisition with QEMU user networking.

Requires the normal kernel object files from build.bat, NASM, GCC and QEMU.
Set QEMU to override the default QEMU executable path.
"""
import os
from pathlib import Path
import subprocess
import struct
import sys
import time

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "nim_build" / "dhcp_regression"
DEBUG = "--debug" in sys.argv
CTOR = "--ctor" in sys.argv
E1000 = "--e1000" in sys.argv
AHCI = "--ahci" in sys.argv
NVME = "--nvme" in sys.argv
PRIVATE = "--private" in sys.argv
UPDATE = "--update" in sys.argv
STORE = "--store" in sys.argv or UPDATE
POLICY = "--policy" in sys.argv or AHCI or NVME
STUDIO_DEBUG = "--studio-debug" in sys.argv
STUDIO = "--studio" in sys.argv or STUDIO_DEBUG
if STUDIO:
    OUT = ROOT / "nim_build" / ("studio_debug_regression" if STUDIO_DEBUG else "studio_regression")
if POLICY:
    OUT = ROOT / "nim_build" / "policy_regression"
if STORE:
    OUT = ROOT / "nim_build" / "signed_store_regression"
if PRIVATE:
    OUT = ROOT / "nim_build" / "private_regression"
if UPDATE:
    OUT = ROOT / "nim_build" / "update_regression"
if AHCI or NVME:
    OUT = ROOT / "nim_build" / ("nvme_regression" if NVME else "ahci_regression")
if E1000:
    OUT = ROOT / "nim_build" / "e1000_regression"
if DEBUG or CTOR:
    OUT = ROOT / "nim_build" / ("debug_regression" if DEBUG else "ctor_regression")
QEMU = os.environ.get("QEMU", r"C:\Program Files\qemu\qemu-system-x86_64.exe")
PRELOAD_KERNEL = bool(os.environ.get("GEMINI_PRELOAD_KERNEL"))


def run(*args):
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    kernel = (ROOT / "kernel.c").read_text(encoding="utf-8", errors="surrogateescape")
    anchor = "            tls_init();"
    assert kernel.count(anchor) == 1
    kernel = kernel.replace(anchor, anchor + "\n            extern int dhcp_start(void);\n            dhcp_start();")
    run("nasm", "-f", "bin", "tools/capability_test.asm", "-o", OUT / "cap.bin")
    code = (OUT / "cap.bin").read_bytes()
    ident = b"\x7fELF" + bytes([1, 1, 1]) + bytes(9)
    eh = struct.pack("<16sHHIIIIIHHHHHH", ident, 2, 3, 1, 0x08040000,
                     52, 0, 0, 52, 32, 1, 0, 0, 0)
    ph = struct.pack("<8I", 1, 4096, 0x08040000, 0, len(code), len(code), 5, 4096)
    image = (eh + ph).ljust(4096, b"\0") + code
    blob = "static const unsigned char cap_blob[] = {" + ",".join(map(str, image)) + "};\n"
    kernel = blob + kernel
    if STUDIO:
        studio = (ROOT / "posix/STUDIO.ELF").read_bytes()
        blob = "static const unsigned char studio_blob[] = {" + ",".join(map(str, studio)) + "};\n"
        kernel = blob + kernel
    kernel = kernel.replace("            dhcp_start();", """            dhcp_start();
            {
                extern int gemini_exe_load_args(fs_node_t*, const char*);
                fs_node_t* apps = fs_find_child(fs_get_root(), "APPS");
                fs_inject_embedded_file(apps, "CAPALLOW.ELF", cap_blob, %d);
                fs_inject_file(apps, "CAPDENY.ELF", cap_blob, %d);
                gemini_exe_load_args(fs_find_child(apps, "CAPALLOW.ELF"), 0);
                gemini_exe_load_args(fs_find_child(apps, "CAPDENY.ELF"), 0);
            }""" % (len(image), len(image)))
    if STUDIO:
        anchor = '                gemini_exe_load_args(fs_find_child(apps, "CAPDENY.ELF"), 0);'
        assert kernel.count(anchor) == 1
        kernel = kernel.replace(anchor, anchor + """
                fs_inject_embedded_file(apps, "STUDIO.ELF", studio_blob, %d);
                gemini_exe_load_args(fs_find_child(apps, "STUDIO.ELF"), 0);
        """ % len(studio))
    extra_apps = []
    if DEBUG: extra_apps.append("DEBUGTEST.ELF")
    if CTOR: extra_apps.append("CTORTEST.ELF")
    if STUDIO: extra_apps += ["GDEBUG.O", "GDEBUG.H"]
    for filename in extra_apps:
        data = (ROOT / "posix" / filename).read_bytes()
        symbol = "blob_" + filename.replace(".", "_")
        kernel = ("static const unsigned char " + symbol + "[] = {" +
                  ",".join(map(str, data)) + "};\n") + kernel
        anchor = '                gemini_exe_load_args(fs_find_child(apps, "CAPDENY.ELF"), 0);'
        addition = '\n                fs_inject_file(apps, "' + filename + '", ' + symbol + ', ' + str(len(data)) + ');'
        if DEBUG or CTOR:
            addition += '\n                gemini_exe_load_args(fs_find_child(apps, "' + filename + '"), 0);'
        assert kernel.count(anchor) == 1
        kernel = kernel.replace(anchor, anchor + addition)
    if PRIVATE:
        for filename in ("PRIVTEST", "PRIVPROB"):
            data = (ROOT / "posix" / (filename + ".ELF")).read_bytes()
            kernel = ("static const unsigned char blob_" + filename + "[] = {" +
                      ",".join(map(str, data)) + "};\n") + kernel
            anchor = '                gemini_exe_load_args(fs_find_child(apps, "CAPDENY.ELF"), 0);'
            addition = '\n                fs_inject_file(apps, "' + filename + '.ELF", blob_' + filename + ', ' + str(len(data)) + ');'
            if filename == "PRIVTEST":
                addition += '\n                gemini_exe_load_args(fs_find_child(apps, "PRIVTEST.ELF"), 0);'
            assert kernel.count(anchor) == 1
            kernel = kernel.replace(anchor, anchor + addition)
    if POLICY:
        kernel = kernel.replace("            dhcp_start();", "            (void)0;")
        anchor = "if (network_is_ready()) { extern void dhcp_load_persistent(void); dhcp_load_persistent(); }"
        assert kernel.count(anchor) == 1
        kernel = kernel.replace(anchor, anchor + """
        {
            extern int dhcp_persistent_enabled(void);
            extern int dhcp_set_persistent(int);
            if (dhcp_persistent_enabled()) serial_write_string("POLICY:restored\\r\\n");
            else if (dhcp_set_persistent(1) == 0) serial_write_string("POLICY:saved\\r\\n");
            else serial_write_string("POLICY:failed\\r\\n");
        }""")
    if STORE:
        import socket
        import package_sign
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric import rsa
        key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        private, public = OUT / "private.pem", OUT / "public.pem"
        private.write_bytes(key.private_bytes(serialization.Encoding.PEM,
                            serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
        public.write_bytes(key.public_key().public_bytes(serialization.Encoding.PEM,
                           serialization.PublicFormat.SubjectPublicKeyInfo))
        package_sign.provision([public], OUT / "keys.h")
        package_sign.pack(private, "HELLO", "1.0", [],
                          [ROOT / "apps_out" / "HELLO.GEXE"], OUT / "hello.gpk")
        if UPDATE:
            package_sign.pack(private, "HELLO", "10.0.1", [],
                              [ROOT / "apps_out" / "HELLO.GEXE"], OUT / "next.gpk")
        private.unlink()
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]
        kernel = '#include "app_store.h"\n#include "appget.h"\n' + kernel
        anchor = "        network_poll();"
        assert kernel.count(anchor) >= 1
        kernel = kernel.replace(anchor, anchor + """
        {
            static int test_stage;
            if (test_stage == 0) {
                app_set_repo("http://10.0.2.2:%d");
                if (store_refresh() == 0) test_stage = 1;
            } else if (test_stage == 1 && store_catalog_count) {
                if (store_install(&store_catalog[0]) == 0) test_stage = 2;
            }
            %s
        }""" % (port, """
            else if (test_stage == 2 && store_find_installed("HELLO.GPK")) {
                extern volatile uint32_t timer_ticks;
                static uint32_t ready;
                if (!ready) ready = timer_ticks + 180;
                if ((int32_t)(timer_ticks - ready) >= 0 &&
                    store_update(&store_catalog[0]) == 0) test_stage = 3;
            }
            """ if UPDATE else ""), 1)
    (OUT / "kernel.c").write_text(kernel, encoding="utf-8", errors="surrogateescape")
    names = ("kernel", "desktop", "gui", "fs", "network", "ethernet", "ip",
             "udp", "dhcp", "syscall", "tls", "ata", "process", "elf", "gemini_exe", "appget", "linux", "util")
    flags = ["gcc", "-m32", "-ffreestanding", "-mgeneral-regs-only",
             "-mno-80387", "-DNETWORK_ENABLED", "-I" + str(ROOT),
             "-Ivendor/bearssl-0.6/inc"]
    for name in names:
        extra = ["-DSTORAGE_TEST_NVME"] if NVME and name == "ata" else []
        if STORE and name == "appget":
            extra = ['-DPACKAGE_KEYS_HEADER="' + (OUT / "keys.h").as_posix() + '"']
        run(*flags, *extra, "-c", OUT / "kernel.c" if name == "kernel" else name + ".c",
            "-o", OUT / (name + ".o"))
    bat = (ROOT / "build.bat").read_text(errors="replace")
    line = next(s for s in bat.splitlines() if s.startswith("ld -m i386pe -T linker.ld "))
    objects = line.split()[5:]
    objects = objects[:objects.index("-o")]
    replacements = {name + ".o": OUT / (name + ".o") for name in names}
    run("ld", "-m", "i386pe", "-T", "linker.ld",
        *[replacements.get(o, o) for o in objects], "-o", OUT / "kernel.tmp", "--image-base=0")
    run("objcopy", "-O", "binary", "-j", ".text", OUT / "kernel.tmp", OUT / "kernel.bin")
    sectors = ((OUT / "kernel.bin").stat().st_size + 511) // 512
    for src, dst in (("stage2.asm", "stage2.bin"), ("boot.asm", "boot.bin")):
        preloaded = ["-DKERNEL_PRELOADED=1"] if src == "stage2.asm" and PRELOAD_KERNEL else []
        run("nasm", "-f", "bin", "-DKERNEL_SECTORS=" + str(sectors), *preloaded, src, "-o", OUT / dst)
    image = OUT / "test.img"
    with image.open("wb") as f:
        for name in ("boot.bin", "stage2.bin", "kernel.bin"):
            f.write((OUT / name).read_bytes())
        f.truncate(50331648)
    if NVME:
        with (OUT / "nvme.img").open("wb") as f:
            f.truncate(50331648)
    log = OUT / "serial.log"
    log.write_bytes(b"")
    server = None
    if STORE:
        server = subprocess.Popen([sys.executable, "tools/serve_app_store.py",
                                   "--directory", str(OUT), "--port", str(port)],
                                  cwd=ROOT, stdout=subprocess.DEVNULL)
        time.sleep(1)
        if server.poll() is not None:
            raise RuntimeError("Store test server failed to start")
    try:
        for boot in range(2 if POLICY else 1):
            run_vm(image, log, boot)
    finally:
        if server:
            server.terminate()
            server.wait(timeout=15)


def run_vm(image, log, boot):
    log.write_bytes(b"")
    storage_args = []
    if NVME:
        storage_args = ["-drive", f"file={OUT / 'nvme.img'},format=raw,if=none,id=nvmed",
                        "-device", "nvme,drive=nvmed,serial=GEMINITEST"]
    machine = "q35,accel=tcg" if AHCI else "pc,accel=tcg"
    preload_args = ["-device", f"loader,file={OUT / 'kernel.bin'},addr=0x200000"] if PRELOAD_KERNEL else []
    vm = subprocess.Popen([QEMU, "-machine", machine, "-cpu", "max",
                           "-m", "512M", *preload_args, "-drive", f"file={image},format=raw,if=ide,snapshot={'off' if POLICY and not NVME else 'on'}", *storage_args,
                           "-display", "none", "-serial", f"file:{log}", "-monitor", "stdio" if STUDIO else "none",
                           "-netdev", "user,id=net0", "-device", ("e1000" if E1000 else "rtl8139") + ",netdev=net0",
                           "-no-reboot", "-no-shutdown"], cwd=ROOT,
                          stdin=subprocess.PIPE if STUDIO else None, stdout=subprocess.DEVNULL)
    try:
        deadline = time.monotonic() + 300
        sent_build = sent_run = sent_resume = swapped = False
        while time.monotonic() < deadline and vm.poll() is None:
            data = log.read_bytes()
            if STUDIO and b"STUDIO:ready" in data and not sent_build:
                vm.stdin.write(b"sendkey ctrl-g\n"); vm.stdin.flush(); sent_build = True
            if STUDIO and b"STUDIO:build-ok" in data and not sent_run:
                vm.stdin.write(b"sendkey ctrl-t\n" if STUDIO_DEBUG else b"sendkey ctrl-r\n"); vm.stdin.flush(); sent_run = True
            if (AHCI or NVME) and boot and b"FS: initialized" in data:
                raise RuntimeError("Storage filesystem did not persist across reboot")
            if STUDIO_DEBUG and b"STUDIO:debug-stopped" in data and not sent_resume:
                vm.stdin.write(b"sendkey ctrl-x\n"); vm.stdin.flush(); sent_resume = True
            if UPDATE and not swapped and b"APP STORE: App installed." in data:
                import shutil
                shutil.copyfile(OUT / "next.gpk", OUT / "hello.gpk")
                swapped = True
            if (DEBUG and b"DEBUGTEST:failed" in data) or (CTOR and b"CTORTEST:failed" in data):
                raise RuntimeError("Debug or constructor test failed; inspect " + str(log))
            if PRIVATE and b"PRIVTEST:failed" in data:
                raise RuntimeError("Private storage test failed; inspect " + str(log))
            if STORE and b"APP STORE: Package signature or manifest rejected." in data:
                raise RuntimeError("Store signature rejected; inspect " + str(log))
            if (AHCI or NVME) and b"POLICY:failed" in data:
                raise RuntimeError("Storage write failed; inspect " + str(log))
            if POLICY and b"POLICY:failed" in data:
                raise RuntimeError("Could not save DHCP policy; inspect " + str(log))
            if POLICY and (b"POLICY:saved" if boot == 0 else b"POLICY:restored") not in data:
                time.sleep(2)
                continue
            if STUDIO and b"STUDIO:build-failed" in data:
                raise RuntimeError("Studio build failed; inspect " + str(log))
            if b"CAPTEST:FAIL" in data:
                raise RuntimeError("Keyboard permission test failed")
            if E1000 and b"e1000: initialization complete" not in data:
                time.sleep(2)
                continue
            storage_marker = b"Storage: NVMe ready" if NVME else b"Storage: AHCI ready"
            if (AHCI or NVME) and storage_marker not in data:
                time.sleep(2)
                continue
            if all(marker in data for marker in (b"DHCP: lease acquired",
                   b"CAPTEST:network allowed", b"CAPTEST:network denied")) and (
                    not STUDIO or b"STUDIO:run-ok" in data) and (
                    not STORE or b"APP STORE: App installed." in data) and (
                    not PRIVATE or b"PRIVTEST:passed" in data) and (
                    not UPDATE or b"APP STORE: App updated." in data) and (
                    not DEBUG or b"DEBUGTEST:passed" in data) and (
                    not CTOR or b"CTORTEST:passed" in data):
                print("Signed Store installation passed in QEMU." if STORE else
                      "Studio build and run passed in QEMU." if STUDIO else
                      "DHCP policy saved and restored in QEMU." if POLICY and boot else
                      "DHCP and process permissions passed in QEMU.")
                return
            if b"PANIC:" in data:
                break
            time.sleep(2)
        raise RuntimeError("QEMU test did not finish; inspect " + str(log))
    finally:
        vm.terminate()
        vm.wait(timeout=15)


if __name__ == "__main__":
    main()
