@echo off
"C:\Program Files\qemu\qemu-system-x86_64.exe" -machine pc,accel=whpx -vga std -m 128M -drive file=gemini-os-v8.img,format=raw,if=ide -boot c -serial file:serial.log -monitor none -display sdl -netdev user,id=net0 -device rtl8139,netdev=net0 -qmp tcp:127.0.0.1:4444,server,nowait -no-shutdown -no-reboot -usb
