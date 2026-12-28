#!/usr/bin/env python3
"""Boot a small disposable kernel twice and verify runtime filesystem persistence."""
import os
from pathlib import Path
import subprocess
import time

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "nim_build" / "fs_persistence_regression"
QEMU = Path(os.environ.get("QEMU", "C:/Program Files/qemu/qemu-system-x86_64.exe"))


def run(args):
    print("+", subprocess.list2cmdline([str(a) for a in args]), flush=True)
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)


def build():
    OUT.mkdir(parents=True, exist_ok=True)
    kernel = (ROOT / "kernel.c").read_text(encoding="utf-8", errors="surrogateescape")
    anchor = '    serial_write_string("FS ok\\r\\n");\n'
    if kernel.count(anchor) != 1:
        raise SystemExit("Cannot locate filesystem-ready insertion point.")
    insertion = anchor + r'''    {
        fs_node_t* root = fs_get_root();
        fs_node_t* appdata = fs_get_appdata();
        fs_node_t* saved = appdata ? fs_find_child(appdata, "PERSIST.TXT") : 0;
        fs_node_t* apps = root ? fs_find_child(root, "APPS") : 0;
        fs_node_t* emb = apps ? fs_find_child(apps, "EMBTEST.BIN") : 0;
        fs_node_t* embdel = apps ? fs_find_child(apps, "EMBDEL.BIN") : 0;
        fs_node_t* embperm = apps ? fs_find_child(apps, "EMBPERM.BIN") : 0;
        fs_node_t* recycle = root ? fs_find_child(root, "$RECYCLE") : 0;
        fs_node_t* recycled = recycle ? fs_find_child(recycle, "EMBDEL.BIN") : 0;
        fs_node_t* tombstones = root ? fs_find_child(root, "$TOMBSTONES") : 0;
        int data_ok = saved && saved->data && saved->size == 10 &&
                      memcmp(saved->data, "persist-v1", 10) == 0;
        int emb_original = emb && emb->data && emb->size == 8 &&
                           memcmp(emb->data, "ORIGINAL", 8) == 0;
        int emb_user = emb && emb->data && emb->size == 8 &&
                       memcmp(emb->data, "USEREDT!", 8) == 0;
        int del_original = embdel && embdel->data && embdel->size == 8 &&
                           memcmp(embdel->data, "DELETED!", 8) == 0;
        int perm_original = embperm && embperm->data && embperm->size == 8 &&
                            memcmp(embperm->data, "PERMDEL!", 8) == 0;
        int recycled_ok = recycled && recycled->data && recycled->size == 8 &&
                          memcmp(recycled->data, "DELETED!", 8) == 0;
        if (!saved) {
            serial_write_string("PERSISTTEST:first-boot\r\n");
            saved = appdata ? fs_create_file(appdata, "PERSIST.TXT", 10) : 0;
            if (saved && saved->data) {
                memcpy(saved->data, "persist-v1", 10);
                saved->size = 10;
                fs_mark_dirty(saved);
            }
            if (emb_original) {
                memcpy(emb->data, "USEREDT!", 8);
                fs_mark_dirty(emb);
            }
            int delete_ok = del_original && perm_original &&
                            fs_delete(embdel) == 0 &&
                            fs_delete_permanent(embperm) == 0;
            if (saved && emb_original && delete_ok && fs_sync() == 0)
                serial_write_string("PERSISTTEST:saved\r\n");
            else
                serial_write_string("PERSISTTEST:FAIL-save\r\n");
        } else {
            if (data_ok) serial_write_string("PERSISTTEST:data-restored\r\n");
            else serial_write_string("PERSISTTEST:FAIL-data\r\n");
            if (emb_user) serial_write_string("PERSISTTEST:embedded-preserved\r\n");
            else serial_write_string("PERSISTTEST:FAIL-embedded\r\n");
            if (!embdel && !embperm && recycled_ok && tombstones)
                serial_write_string("PERSISTTEST:deletion-preserved\r\n");
            else
                serial_write_string("PERSISTTEST:FAIL-deletion\r\n");
            if (data_ok && emb_user && !embdel && !embperm && recycled_ok && tombstones)
                serial_write_string("PERSISTTEST:passed\r\n");
        }
    }
'''
    (OUT / "kernel.c").write_text(kernel.replace(anchor, insertion), encoding="utf-8", errors="surrogateescape")

    (OUT / "apps_snapshot.c").write_text(r'''#include "fs.h"
static const unsigned char embedded_original[] = {'O','R','I','G','I','N','A','L'};
static const unsigned char embedded_deleted[] = {'D','E','L','E','T','E','D','!'};
static const unsigned char embedded_perm[] = {'P','E','R','M','D','E','L','!'};
void apps_restore_snapshot(void) {
    fs_node_t* root = fs_get_root();
    fs_node_t* apps = root ? fs_find_child(root, "APPS") : 0;
    if (!apps) apps = fs_create_dir(root, "APPS");
    if (apps) fs_inject_embedded_file(apps, "EMBTEST.BIN", embedded_original, 8);
    if (apps) fs_inject_embedded_file(apps, "EMBDEL.BIN", embedded_deleted, 8);
    if (apps) fs_inject_embedded_file(apps, "embperm.bin", embedded_perm, 8);
}
''', encoding="utf-8")
    (OUT / "fs_snapshot.c").write_text("void fs_restore_snapshot(void) {}\n", encoding="utf-8")
    (OUT / "blob.asm").write_text("section .rodata\n", encoding="utf-8")

    flags = ["gcc", "-m32", "-ffreestanding", "-mgeneral-regs-only", "-mno-80387",
             "-DNETWORK_ENABLED", "-I" + str(ROOT)]
    for name in ("kernel", "fs", "apps_snapshot", "fs_snapshot"):
        generated = OUT / (name + ".c")
        source = generated if generated.exists() else ROOT / (name + ".c")
        run([*flags, "-c", source, "-o", OUT / (name + ".o")])
    run(["nasm", "-f", "win32", OUT / "blob.asm", "-o", OUT / "blob.o"])

    bat = (ROOT / "build.bat").read_text(errors="replace")
    line = next(s for s in bat.splitlines() if s.startswith("ld -m i386pe -T linker.ld "))
    objects = line.split()[5:]
    objects = objects[:objects.index("-o")]
    replacements = {
        "kernel.o": OUT / "kernel.o",
        "fs.o": OUT / "fs.o",
        "apps_snapshot.o": OUT / "apps_snapshot.o",
        "fs_snapshot.o": OUT / "fs_snapshot.o",
        "apps_snapshot_blob.o": OUT / "blob.o",
    }
    run(["ld", "-m", "i386pe", "-T", "linker.ld",
         *[replacements.get(o, o.replace("\\\\", "\\")) for o in objects],
         "-o", OUT / "kernel.tmp", "--image-base=0"])
    run(["objcopy", "-O", "binary", "-j", ".text", OUT / "kernel.tmp", OUT / "kernel.bin"])
    sectors = ((OUT / "kernel.bin").stat().st_size + 511) // 512
    for source, output in (("stage2.asm", "stage2.bin"), ("boot.asm", "boot.bin")):
        run(["nasm", "-f", "bin", "-DKERNEL_SECTORS=" + str(sectors), source, "-o", OUT / output])
    image = OUT / "test.img"
    with image.open("wb") as target:
        for name in ("boot.bin", "stage2.bin", "kernel.bin"):
            target.write((OUT / name).read_bytes())
        target.truncate(50331648)
    return image


def boot_once(image, markers, timeout=180):
    log = OUT / "serial.log"
    log.write_bytes(b"")
    proc = subprocess.Popen([str(QEMU), "-machine", "pc,accel=tcg", "-cpu", "max", "-m", "512M",
                             "-drive", "file=" + str(image) + ",format=raw,if=ide,snapshot=off",
                             "-display", "none", "-serial", "file:" + str(log),
                             "-monitor", "none", "-no-reboot", "-no-shutdown"], cwd=ROOT)
    try:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline and proc.poll() is None:
            data = log.read_bytes()
            if b"PERSISTTEST:FAIL" in data:
                raise RuntimeError("Persistence test failed; see " + str(log))
            if all(marker in data for marker in markers):
                return data
            time.sleep(1)
        raise RuntimeError("Persistence test timed out; see " + str(log))
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()


def main():
    image = build()
    first = boot_once(image, (b"PERSISTTEST:first-boot", b"PERSISTTEST:saved"))
    second = boot_once(image, (b"PERSISTTEST:data-restored",
                               b"PERSISTTEST:embedded-preserved",
                               b"PERSISTTEST:deletion-preserved",
                               b"PERSISTTEST:passed"))
    if b"FS: restored from disk" not in second:
        raise RuntimeError("Second boot did not restore the on-disk filesystem")
    print("Filesystem persistence test passed")
    print("Serial log:", OUT / "serial.log")


if __name__ == "__main__":
    main()
