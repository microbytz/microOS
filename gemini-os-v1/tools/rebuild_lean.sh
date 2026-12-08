#!/bin/bash
# one-command lean solitaire-validation rebuild: winebox -> WINEBOX.ELF ->
# lean apps_snapshot (WINEBOX+SOL+CARDS only) -> kernel -> image
set -e
export PATH="$PATH:/c/mingw64/bin"
cd "$(dirname "$0")/.."
echo "[1/6] winebox.o"
gcc -m32 -ffreestanding -nostdlib -fno-stack-protector -fno-pic -mgeneral-regs-only -mno-80387 -O2 -Ilibc -Iposix -c posix/winebox.c -o posix/winebox.o 2>wberr.txt || { head -20 wberr.txt; exit 1; }
echo "[2/6] WINEBOX.ELF"
ld -m i386pe --image-base 0 -T tools/posix.ld posix_build/crt0.o posix/winebox.o posix_build/compat.o posix_build/cpp_support.o posix_build/setjmp.o posix_build/eh.o posix_build/ehbegin.o posix_build/ehend.o posix_build/eh_support.o posix_build/fpbits.o posix_build/libc.o -o posix_build/winebox.tmp.exe 2>wblink.txt || { head -20 wblink.txt; exit 1; }
objcopy -O elf32-i386 posix_build/winebox.tmp.exe posix/WINEBOX.ELF
python -c "print('  mintrack in ELF:', b'mintrack' in open('posix/WINEBOX.ELF','rb').read())"
echo "[3/6] lean apps_snapshot.c"
python tools/build_lean_snapshot.py || { echo "lean snapshot gen failed"; exit 1; }
gcc -m32 -ffreestanding -mgeneral-regs-only -mno-80387 -DNETWORK_ENABLED -c apps_snapshot.c -o apps_snapshot.o 2>snaperr.txt || { head -5 snaperr.txt; exit 1; }
echo "[4/6] kernel link"
ld -m i386pe -T linker.ld kernel.o util.o idt.o pmm.o paging.o interrupt.o pic.o isr.o keyboard.o vesa.o gui.o desktop.o mouse.o fs.o ata.o syscall.o process.o tss.o speaker.o user_profile.o network.o pci.o rtl8139.o ethernet.o arp.o ip.o icmp.o udp.o tcp.o dns.o http.o browser.o signal.o linux.o tls.o trust_anchors.generated.o gemini_exe.o elf.o appget.o fs_snapshot.o apps_snapshot.o bearssl_obj/bearssl.lib -o kernel.tmp --image-base=0 2>klink.txt || { head -5 klink.txt; exit 1; }
objcopy -O binary -j .text kernel.tmp kernel.bin
echo "[5/6] boot binaries"
KS=$(python -c "import math,os;print(math.ceil(os.path.getsize('kernel.bin')/512))")
nasm -f bin -DKERNEL_SECTORS=$KS stage2.asm -o stage2.bin
nasm -f bin -DKERNEL_SECTORS=$KS boot.asm -o boot.bin
echo "[6/6] image"
python - <<'PYEOF'
data = open('boot.bin','rb').read() + open('stage2.bin','rb').read() + open('kernel.bin','rb').read()
open('os-image.img','wb').write(data + bytes(33553920 - len(data)))
print('image packed, kernel sectors:', (len(data)+511)//512)
PYEOF
echo "REBUILD OK"
