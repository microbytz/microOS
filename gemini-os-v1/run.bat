@echo off
setlocal EnableDelayedExpansion

REM ============================================================
REM  run.bat  —  Build and run Gemini OS.
REM  Serial output is captured to serial.log.
REM ============================================================

set "QEMU_EXE=C:\Program Files\qemu\qemu-system-x86_64.exe"
set "BASEDIR=%~dp0"
set "IMAGE=%BASEDIR%os-image.img"
set "SERIAL_LOG=%BASEDIR%serial.log"

echo [run] Stopping any leftover QEMU instance...
taskkill /IM qemu-system-x86_64.exe /F >nul 2>&1
ping -n 2 127.0.0.1 >nul
ver >nul

echo [run] Building the latest OS image...
call "%BASEDIR%build.bat"
if %errorlevel% neq 0 (
    echo [run] ERROR: Build failed.
    exit /b %errorlevel%
)

REM Wipe and pre-create serial log so QEMU can always open it.
if exist "%SERIAL_LOG%" del /f /q "%SERIAL_LOG%"
echo.> "%SERIAL_LOG%"

echo [run] Running QEMU with image: %IMAGE%
echo [run] Serial log: %SERIAL_LOG%
echo [run] Network: User-mode networking (NAT)
echo [run] Display: SDL 1024x768 32-bit color

"%QEMU_EXE%" ^
    -machine pc,accel=tcg ^
    -cpu max ^
    -vga std ^
    -m 512M ^
    -drive file="%IMAGE%",format=raw,if=ide ^
    -boot c ^
    -serial file:"%SERIAL_LOG%" ^
    -monitor none ^
    -display default ^
    -netdev user,id=net0,hostfwd=tcp::8080-:80 ^
    -device rtl8139,netdev=net0 ^
    -no-shutdown ^
    -no-reboot ^
    -usb

echo.
echo [run] QEMU exited.  Serial log: %SERIAL_LOG%
echo.
echo ===== Serial Output (tail) =====
powershell -NoProfile -Command "Get-Content -LiteralPath '%SERIAL_LOG%' -Tail 25"
echo ================================
echo [run] Full log: %SERIAL_LOG%

endlocal
