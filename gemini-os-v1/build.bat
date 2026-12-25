@echo off
setlocal EnableDelayedExpansion
pushd "%~dp0"
echo Building Gemini OS...
echo Build CWD: %CD%

set PATH=%PATH%;C:\mingw64\bin
set CFLAGS=-m32 -ffreestanding -mgeneral-regs-only -mno-80387 -DNETWORK_ENABLED
if "%GEMINI_BOOT_SELFTESTS%"=="1" set CFLAGS=%CFLAGS% -DGEMINI_BOOT_SELFTESTS=1

REM Build POSIX/runtime apps (.ELF) — vendored runtimes (lua/qjs/wasm3/dna/
REM uJ/sqlite/micropython) plus the posix/*.c apps. Must run before
REM build_apps.py, which injects the resulting posix/*.ELF files into /APPS.
if exist tools\build_posix.py (
    python tools\build_posix.py
    if !errorlevel! neq 0 (
        echo Error building posix apps
        exit /b !errorlevel!
    )
)

REM Compile C# programs (posix/cs/*.cs) against DNA corlib - outputs land in
REM posix/*.EXE and are injected into /APPS alongside the other prebuilts.
if exist tools\build_cs.py (
    python tools\build_cs.py
    if !errorlevel! neq 0 (
        echo Error building C# programs
        exit /b !errorlevel!
    )
)

REM Compile Java programs (java/) into uJ packs - JAVA.PAK/JGFX.PAK land in
REM posix/ and are injected into /APPS alongside the other prebuilts.
if exist tools\build_java.py (
    python tools\build_java.py
    if !errorlevel! neq 0 (
        echo Error building Java programs
        exit /b !errorlevel!
    )
)

REM Compile TypeScript programs (posix/ts/*.ts) - typed against gemini.d.ts,
REM outputs land in posix/*.JS and run under QJS.ELF.
if exist tools\build_ts.py (
    python tools\build_ts.py
    if !errorlevel! neq 0 (
        echo Error building TypeScript programs
        exit /b !errorlevel!
    )
)

REM Compile Dart programs (posix/dart/*.dart) - dart2js host compile,
REM outputs land in posix/*.JS and run under QJS.ELF. Needs a Dart SDK
REM (../dart-sdk, or $DART/$DART_SDK); skipped silently if absent.
if exist tools\build_dart.py (
    python tools\build_dart.py
    if !errorlevel! neq 0 (
        echo Error building Dart programs
        exit /b !errorlevel!
    )
)

REM Compile CPython 3.11 native port - PYTHON.ELF lands in posix/ and is
REM injected into /APPS alongside the other prebuilts.
if exist tools\build_python.py (
    python tools\build_python.py
    if !errorlevel! neq 0 (
        echo Error building Python
        exit /b !errorlevel!
    )
)

REM Compile PHP 8.4 native port - PHP.ELF lands in posix/ and is injected
REM into /APPS alongside the other prebuilts.
if exist tools\build_php.py (
    python tools\build_php.py
    if !errorlevel! neq 0 (
        echo Error building PHP
        exit /b !errorlevel!
    )
)

REM Compile GNU bash native port - BASH.ELF lands in posix/ and is injected
REM into /APPS alongside the other prebuilts.
if exist tools\build_bash.py (
    python tools\build_bash.py
    if !errorlevel! neq 0 (
        echo Error building bash
        exit /b !errorlevel!
    )
)

REM Compile Embedded Swift when its toolchain is available.
if exist tools\build_swift.py (
    python tools\build_swift.py
    if !errorlevel! neq 0 (
        echo Error building Swift programs
        exit /b !errorlevel!
    )
)

REM Compile Nim programs into posix/*.ELF before packaging /APPS.
if exist tools\build_nim.py (
    python tools\build_nim.py
    if !errorlevel! neq 0 (
        echo Error building Nim programs
        exit /b !errorlevel!
    )
)

REM Build third-party apps (.GEXE) and generate fs_snapshot.c for /APPS
if exist tools\build_apps.py (
    python tools\build_apps.py
    if !errorlevel! neq 0 (
        echo Error building apps
        exit /b !errorlevel!
    )
)

REM Regenerate fs_snapshot.c (embedded wallpaper + dplus.cfg). No-op when
REM shot.bmp is absent or the output is unchanged.
if exist tools\build_fs_snapshot.py (
    python tools\build_fs_snapshot.py
)

gcc %CFLAGS% -c kernel.c -o kernel.o || goto :compile_error
gcc %CFLAGS% -c util.c -o util.o || goto :compile_error
gcc %CFLAGS% -c idt.c -o idt.o || goto :compile_error
gcc %CFLAGS% -c pmm.c -o pmm.o || goto :compile_error
gcc %CFLAGS% -c paging.c -o paging.o || goto :compile_error
gcc %CFLAGS% -c pic.c -o pic.o || goto :compile_error
gcc %CFLAGS% -c isr.c -o isr.o || goto :compile_error
gcc %CFLAGS% -c keyboard.c -o keyboard.o || goto :compile_error
gcc %CFLAGS% -c vesa.c -o vesa.o || goto :compile_error
gcc %CFLAGS% -c gui.c -o gui.o || goto :compile_error
gcc %CFLAGS% -c desktop.c -o desktop.o || goto :compile_error
gcc %CFLAGS% -c syscall.c -o syscall.o || goto :compile_error
gcc %CFLAGS% -c mouse.c -o mouse.o || goto :compile_error
gcc %CFLAGS% -c fs.c -o fs.o || goto :compile_error
gcc %CFLAGS% -c ata.c -o ata.o || goto :compile_error
gcc %CFLAGS% -c process.c -o process.o || goto :compile_error
gcc %CFLAGS% -c tss.c -o tss.o || goto :compile_error
gcc %CFLAGS% -c speaker.c -o speaker.o || goto :compile_error
gcc %CFLAGS% -c user_profile.c -o user_profile.o || goto :compile_error
gcc %CFLAGS% -c network.c -o network.o || goto :compile_error
gcc %CFLAGS% -c pci.c -o pci.o || goto :compile_error
gcc %CFLAGS% -c rtl8139.c -o rtl8139.o || goto :compile_error
gcc %CFLAGS% -c ethernet.c -o ethernet.o || goto :compile_error
gcc %CFLAGS% -c arp.c -o arp.o || goto :compile_error
gcc %CFLAGS% -c ip.c -o ip.o || goto :compile_error
gcc %CFLAGS% -c icmp.c -o icmp.o || goto :compile_error
gcc %CFLAGS% -c udp.c -o udp.o || goto :compile_error
gcc %CFLAGS% -c dhcp.c -o dhcp.o || goto :compile_error
gcc %CFLAGS% -c tcp.c -o tcp.o || goto :compile_error
gcc %CFLAGS% -c dns.c -o dns.o || goto :compile_error
gcc %CFLAGS% -c http.c -o http.o || goto :compile_error
gcc %CFLAGS% -c browser.c -o browser.o || goto :compile_error
gcc %CFLAGS% -c signal.c -o signal.o || goto :compile_error
gcc %CFLAGS% -c linux.c -o linux.o || goto :compile_error
gcc %CFLAGS% -Ivendor\bearssl-0.6\inc -c tls.c -o tls.o
gcc %CFLAGS% -Ivendor\bearssl-0.6\inc -c trust_anchors.generated.c -o trust_anchors.generated.o
if not exist bearssl_obj mkdir bearssl_obj
set "BEARSSL_NEEDS_BUILD=0"
if not exist bearssl_obj\bearssl.lib set "BEARSSL_NEEDS_BUILD=1"
for /r "vendor\bearssl-0.6\src" %%F in (*.c) do (
    if /I not "%%~nxF"=="sysrng.c" (
        if not exist "bearssl_obj\%%~nF.o" set "BEARSSL_NEEDS_BUILD=1"
    )
)
if "!BEARSSL_NEEDS_BUILD!"=="1" (
    for /r "vendor\bearssl-0.6\src" %%F in (*.c) do (
        if /I not "%%~nxF"=="sysrng.c" (
            if not exist "bearssl_obj\%%~nF.o" (
                gcc %CFLAGS% -DBR_RDRAND=0 -DBR_USE_UNIX_TIME=0 -DBR_USE_URANDOM=0 -DBR_USE_WIN32_RAND=0 -DBR_USE_WIN32_TIME=0 -DBR_SSE2=0 -DBR_AES_X86NI=0 -DBR_POWER8=0 -DBR_INT128=0 -DBR_UMUL128=0 -Ivendor\bearssl-0.6\src -Ivendor\bearssl-0.6\inc -c "%%F" -o "bearssl_obj\%%~nF.o"
                if !errorlevel! neq 0 exit /b !errorlevel!
            )
        )
    )
    if exist bearssl_obj\bearssl.lib del /f /q bearssl_obj\bearssl.lib
    set "ARLIST="
    for %%O in (bearssl_obj\*.o) do set "ARLIST=!ARLIST! "%%O""
    ar rcs bearssl_obj\bearssl.lib !ARLIST!
    if !errorlevel! neq 0 exit /b !errorlevel!
)
gcc %CFLAGS% -c gemini_exe.c -o gemini_exe.o || goto :compile_error
gcc %CFLAGS% -c elf.c -o elf.o || goto :compile_error
gcc %CFLAGS% -Ivendor\bearssl-0.6\inc -c appget.c -o appget.o || goto :compile_error
if exist fs_snapshot.c (
    python tools\compile_if_stale.py fs_snapshot.o fs_snapshot.c
) else (
    gcc %CFLAGS% -c fs_snapshot_stub.c -o fs_snapshot.o
)
if exist apps_snapshot.c (
    python tools\compile_if_stale.py apps_snapshot.o apps_snapshot.c
    if exist apps_snapshot.asm (
        nasm -f win32 apps_snapshot.asm -o apps_snapshot_blob.o
    )
) else (
    gcc %CFLAGS% -c apps_snapshot_stub.c -o apps_snapshot.o
)
if %errorlevel% neq 0 (
    echo Error compiling source files
    exit /b %errorlevel%
)

nasm -f win32 interrupt.asm -o interrupt.o
if %errorlevel% neq 0 (
    echo Error assembling interrupt.asm
    exit /b %errorlevel%
)

copy /y interrupt.o interrupt_alias.o >nul 2>&1

ld -m i386pe -T linker.ld kernel.o util.o idt.o pmm.o paging.o interrupt.o pic.o isr.o keyboard.o vesa.o gui.o desktop.o mouse.o fs.o ata.o syscall.o process.o tss.o speaker.o user_profile.o network.o pci.o rtl8139.o ethernet.o arp.o ip.o icmp.o udp.o dhcp.o tcp.o dns.o http.o browser.o signal.o linux.o tls.o trust_anchors.generated.o gemini_exe.o elf.o appget.o fs_snapshot.o apps_snapshot.o apps_snapshot_blob.o bearssl_obj\bearssl.lib -o kernel.tmp --image-base=0
if %errorlevel% neq 0 (
    echo Error linking kernel
    exit /b %errorlevel%
)

objcopy -O binary -j .text kernel.tmp kernel.bin
if %errorlevel% neq 0 (
    echo Error creating kernel.bin with objcopy
    exit /b %errorlevel%
)

python tools\verify_kernel_image.py || exit /b 1

for /f %%S in ('powershell -NoProfile -Command "[int][Math]::Ceiling((Get-Item 'kernel.bin').Length / 512.0)"') do set KERNEL_SECTORS=%%S

REM Guard: the kernel loads at LBA 5 and fs.h's FS_META_LBA is where
REM filesystem metadata lives on disk. If the kernel ever grows to/over that
REM boundary, fs_sync() would overwrite the kernel image — fail the build
REM instead of shipping a self-corrupting disk. Read the LBA from fs.h so it
REM can't drift out of sync with the header.
for /f "tokens=3" %%L in ('findstr /r /c:"#define FS_META_LBA" fs.h') do set FS_META_LBA=%%L
if not defined FS_META_LBA set FS_META_LBA=65000
set /a KERNEL_END_SECTOR=5+KERNEL_SECTORS
if !KERNEL_END_SECTOR! GEQ !FS_META_LBA! (
    echo.
    echo BUILD FAILED: kernel.bin reaches LBA !KERNEL_END_SECTOR!, which overlaps
    echo FS_META_LBA !FS_META_LBA!. Grow the disk layout ^(fs.h FS_META_LBA / image
    echo size^) before adding more kernel code.
    exit /b 1
)

if exist stage2.asm (
    nasm -f bin -DKERNEL_SECTORS=!KERNEL_SECTORS! stage2.asm -o stage2.bin
    if !errorlevel! neq 0 (
        echo Error compiling stage2.asm
        exit /b !errorlevel!
    )
) else (
    if exist stage2.bin del /f /q stage2.bin >nul 2>&1
)

nasm -f bin -DKERNEL_SECTORS=!KERNEL_SECTORS! boot.asm -o boot.bin
if !errorlevel! neq 0 (
    echo Error compiling boot.asm
    exit /b !errorlevel!
)

if exist stage2.bin (
    cmd /c "copy /b boot.bin+stage2.bin+kernel.bin os-image.bin /y >nul"
) else (
    cmd /c "copy /b boot.bin+kernel.bin os-image.bin /y >nul"
)
if %errorlevel% neq 0 (
    echo Error creating os-image.bin
    exit /b %errorlevel%
)

if exist padding.bin del /f /q padding.bin >nul 2>&1

powershell -Command "$size = (Get-Item 'os-image.bin').length; $padSize = 50331648 - $size; if ($padSize -lt 0) { Write-Error 'Kernel too large for target image size'; exit 1 }; $zero_array = New-Object byte[] $padSize; [IO.File]::WriteAllBytes('padding.bin', $zero_array); cmd /c 'copy /b os-image.bin+padding.bin gemini-os-v8.img /y >nul'"
if %errorlevel% neq 0 (
    echo Error creating gemini-os-v8.img
    exit /b %errorlevel%
)

REM The El Torito u16 sector-count field caps boot images at 32MB; the raw
REM gemini-os-v8.img is now 48MB, so only emit the ISO while the image fits.
powershell -Command "if ((Get-Item 'gemini-os-v8.img').Length -gt 33553920) { exit 1 } else { exit 0 }"
if %errorlevel% equ 0 (
    if exist gemini-os.iso del /f /q gemini-os.iso >nul 2>&1
    node "%~dp0tools\make_iso.mjs" "%~dp0gemini-os-v8.img" "%~dp0gemini-os.iso"
    if %errorlevel% neq 0 (
        echo Error creating gemini-os.iso
        exit /b %errorlevel%
    )
) else (
    echo Skipping gemini-os.iso: image exceeds the 32MB El Torito limit
    if exist gemini-os.iso del /f /q gemini-os.iso >nul 2>&1
)

echo.
echo Build successful!
echo   Raw disk image: gemini-os-v8.img
if exist gemini-os.iso echo   Bootable ISO   : gemini-os.iso
echo You can run it by typing '.\run.bat'
goto :build_done

:compile_error
echo.
echo BUILD FAILED - see compiler error above
exit /b 1

:build_done
popd
endlocal
exit /b 0
