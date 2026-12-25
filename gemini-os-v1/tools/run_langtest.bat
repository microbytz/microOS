@echo off
REM Launch QEMU for the language-runtime test: monitor on TCP 4444 (HMP),
REM serial captured to serial_drive.log (qemu_drive.py/qemu_langtest.py
REM expect exactly these).
setlocal
set "QEMU_EXE=C:\Program Files\qemu\qemu-system-x86_64.exe"
set "BASEDIR=%~dp0.."
set "IMAGE=%BASEDIR%\gemini-os-v8.img"
set "SERIAL_LOG=%BASEDIR%\serial_drive.log"

if exist "%SERIAL_LOG%" del /f /q "%SERIAL_LOG%"
echo.> "%SERIAL_LOG%"

"%QEMU_EXE%" ^
    -machine pc,accel=tcg ^
    -cpu max ^
    -vga std ^
    -m 512M ^
    -drive file="%IMAGE%",format=raw,if=ide ^
    -boot c ^
    -serial file:"%SERIAL_LOG%" ^
    -monitor tcp:127.0.0.1:4444,server,nowait ^
    -display default ^
    -netdev user,id=net0 ^
    -device rtl8139,netdev=net0 ^
    -no-shutdown ^
    -no-reboot ^
    -usb
endlocal
