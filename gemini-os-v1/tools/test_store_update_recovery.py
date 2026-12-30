#!/usr/bin/env python3
"""Verify power-loss recovery of staged Store updates across native disk reboots."""
import os
from pathlib import Path
import subprocess
import time

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "nim_build" / "store_update_recovery"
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
        fs_node_t* setup = appdata ? fs_find_child(appdata, "RECOVERYSETUP.TXT") : 0;
        fs_node_t* store = root ? fs_find_child(root, "STOREAPPS") : 0;
        fs_node_t* versions = root ? fs_find_child(root, "STOREVERS") : 0;
        if (!setup) {
            serial_write_string("STORERECOVERYTEST:first-boot\r\n");
            if (!store) store = fs_create_dir(root, "STOREAPPS");
            if (!versions) versions = fs_create_dir(root, "STOREVERS");
            int made = 0;
#define PUT_FILE(dir, filename, text) do { \
            fs_node_t* tf = fs_create_file(dir, filename, sizeof(text) - 1); \
            if (tf && tf->data) { \
                memcpy(tf->data, text, sizeof(text) - 1); \
                tf->size = sizeof(text) - 1; \
                fs_mark_dirty(tf); \
                made++; \
            } \
        } while (0)
#define PUT_VERSION(dir, filename, text) do { \
            fs_node_t* tf = fs_create_file(dir, filename, 25); \
            if (tf && tf->data) { \
                memcpy(tf->data, text, sizeof(text) - 1); \
                tf->size = 25; \
                fs_mark_dirty(tf); \
                made++; \
            } \
        } while (0)
            if (store) {
                PUT_FILE(store, "ROLL.ELF", "OLDROLL");
                PUT_FILE(store, "ROLL.ELF.PENDING", "NEWROLL");
                PUT_FILE(store, "MIDDLE.ELF.PENDING", "NEWMID");
                PUT_FILE(store, "MIDDLE.ELF.BACKUP", "OLDMID");
                PUT_FILE(store, "COMMIT.ELF", "NEWCOMMIT");
                PUT_FILE(store, "COMMIT.ELF.BACKUP", "OLDCOMMIT");
                PUT_FILE(store, "BACK.ELF.BACKUP", "OLDBACK");
            }
            if (versions) {
                PUT_VERSION(versions, "ROLL.ELF", "1.0");
                PUT_VERSION(versions, "MIDDLE.ELF", "10.0.1");
                PUT_VERSION(versions, "COMMIT.ELF", "10.0.1");
                PUT_VERSION(versions, "BACK.ELF", "10.0.1");
                PUT_VERSION(versions, "ROLL.ELF.BACKVER", "1.0");
                PUT_VERSION(versions, "MIDDLE.ELF.BACKVER", "1.0");
                PUT_VERSION(versions, "COMMIT.ELF.BACKVER", "1.0");
                PUT_VERSION(versions, "BACK.ELF.BACKVER", "1.0");
                PUT_VERSION(versions, "ORPHAN.ELF.BACKVER", "1.0");
            }
#undef PUT_VERSION
#undef PUT_FILE
            setup = appdata ? fs_create_file(appdata, "RECOVERYSETUP.TXT", 4) : 0;
            if (setup && setup->data) {
                memcpy(setup->data, "done", 4);
                setup->size = 4;
                fs_mark_dirty(setup);
            }
            if (made == 16 && setup && fs_sync() == 0)
                serial_write_string("STORERECOVERYTEST:setup\r\n");
            else
                serial_write_string("STORERECOVERYTEST:FAIL-setup\r\n");
        } else {
#define FILE_IS(node, text) ((node) && (node)->data && \
        (node)->size == sizeof(text) - 1 && \
        memcmp((node)->data, text, sizeof(text) - 1) == 0)
#define VERSION_IS(node, text) ((node) && (node)->data && \
        (node)->size == 25 && \
        memcmp((node)->data, text, sizeof(text) - 1) == 0 && \
        (node)->data[sizeof(text) - 1] == 0)
            fs_node_t* roll = store ? fs_find_child(store, "ROLL.ELF") : 0;
            fs_node_t* middle = store ? fs_find_child(store, "MIDDLE.ELF") : 0;
            fs_node_t* commit = store ? fs_find_child(store, "COMMIT.ELF") : 0;
            fs_node_t* back = store ? fs_find_child(store, "BACK.ELF") : 0;
            fs_node_t* rollver = versions ? fs_find_child(versions, "ROLL.ELF") : 0;
            fs_node_t* middlever = versions ? fs_find_child(versions, "MIDDLE.ELF") : 0;
            fs_node_t* commitver = versions ? fs_find_child(versions, "COMMIT.ELF") : 0;
            fs_node_t* backver = versions ? fs_find_child(versions, "BACK.ELF") : 0;
            int clean = store && versions &&
                        !fs_find_child(store, "ROLL.ELF.PENDING") &&
                        !fs_find_child(store, "MIDDLE.ELF.PENDING") &&
                        !fs_find_child(store, "MIDDLE.ELF.BACKUP") &&
                        !fs_find_child(store, "COMMIT.ELF.BACKUP") &&
                        !fs_find_child(store, "BACK.ELF.BACKUP") &&
                        !fs_find_child(versions, "ROLL.ELF.BACKVER") &&
                        !fs_find_child(versions, "MIDDLE.ELF.BACKVER") &&
                        !fs_find_child(versions, "COMMIT.ELF.BACKVER") &&
                        !fs_find_child(versions, "BACK.ELF.BACKVER") &&
                        !fs_find_child(versions, "ORPHAN.ELF.BACKVER");
            int ok = FILE_IS(roll, "OLDROLL") &&
                     FILE_IS(middle, "OLDMID") &&
                     FILE_IS(commit, "NEWCOMMIT") &&
                     FILE_IS(back, "OLDBACK") &&
                     VERSION_IS(rollver, "1.0") &&
                     VERSION_IS(middlever, "1.0") &&
                     VERSION_IS(commitver, "10.0.1") &&
                     VERSION_IS(backver, "1.0") && clean;
#undef VERSION_IS
#undef FILE_IS
            if (ok) serial_write_string("STORERECOVERYTEST:passed\r\n");
            else serial_write_string("STORERECOVERYTEST:FAIL-state\r\n");
        }
    }
'''
    (OUT / "kernel.c").write_text(kernel.replace(anchor, insertion), encoding="utf-8", errors="surrogateescape")
    (OUT / "apps_snapshot.c").write_text("void apps_restore_snapshot(void) {}\n", encoding="utf-8")
    (OUT / "fs_snapshot.c").write_text("void fs_restore_snapshot(void) {}\n", encoding="utf-8")
    (OUT / "blob.asm").write_text("section .rodata\n", encoding="utf-8")

    flags = ["gcc", "-m32", "-ffreestanding", "-mgeneral-regs-only", "-mno-80387",
             "-DNETWORK_ENABLED", "-I" + str(ROOT), "-I" + str(ROOT / "vendor/bearssl-0.6/inc")]
    for name in ("kernel", "fs", "appget", "apps_snapshot", "fs_snapshot"):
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
        "appget.o": OUT / "appget.o",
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


def boot_once(image, markers, timeout=300):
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
            if b"STORERECOVERYTEST:FAIL" in data or b"PANIC:" in data:
                raise RuntimeError("Store recovery test failed; see " + str(log))
            if all(marker in data for marker in markers):
                return data
            time.sleep(1)
        raise RuntimeError("Store recovery test timed out; see " + str(log))
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()


def main():
    image = build()
    boot_once(image, (b"STORERECOVERYTEST:first-boot", b"STORERECOVERYTEST:setup"))
    second = boot_once(image, (b"STORERECOVERYTEST:passed",))
    if b"APP STORE: recovery rolled-back MIDDLE.ELF" not in second:
        raise RuntimeError("Interrupted update was not rolled back")
    if b"APP STORE: recovery restored-backup BACK.ELF" not in second:
        raise RuntimeError("Orphaned backup was not restored")
    if b"APP STORE: update recovery complete" not in second:
        raise RuntimeError("Recovery completion marker missing")
    third = boot_once(image, (b"STORERECOVERYTEST:passed",))
    if b"FS: restored from disk" not in third:
        raise RuntimeError("Final boot did not restore the on-disk filesystem")
    print("Store update power-loss recovery test passed")
    print("Serial log:", OUT / "serial.log")


if __name__ == "__main__":
    main()
