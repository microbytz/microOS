@echo off
setlocal EnableExtensions EnableDelayedExpansion

set "IMAGE=%~dp0gemini-os-v8.img"

echo ====================================
echo Gemini OS Installer
echo ====================================
echo.
echo This will write the Gemini OS disk image directly to a physical drive.
echo WARNING: this is destructive and can erase the target disk.
echo.

if not exist "%IMAGE%" (
    echo Error: %IMAGE% not found. Run build.bat first.
    pause
    exit /b 1
)

echo Available physical disks:
powershell -NoProfile -Command "Get-CimInstance Win32_DiskDrive | Sort-Object Index | Select-Object @{n='Index';e={$_.Index}}, @{n='Model';e={$_.Model}}, @{n='SizeGB';e={[math]::Round($_.Size/1GB,2)}}, @{n='Interface';e={$_.InterfaceType}}, @{n='MediaType';e={$_.MediaType}} | Format-Table -AutoSize"
echo.
set /p DISK_INDEX="Enter the physical disk index to install to (for example 0): "

if "%DISK_INDEX%"=="" (
    echo Error: no disk index provided.
    pause
    exit /b 1
)

for /f "delims=0123456789" %%A in ("%DISK_INDEX%") do (
    echo Error: disk index must be numeric.
    pause
    exit /b 1
)

echo.
echo Selected disk: PhysicalDrive%DISK_INDEX%
echo Image        : %IMAGE%
echo.
echo Type INSTALL to continue.
set /p CONFIRM="Confirmation: "

if /i not "%CONFIRM%"=="INSTALL" (
    echo Installation cancelled.
    pause
    exit /b 0
)

echo.
echo Writing image to \\.\PhysicalDrive%DISK_INDEX% ...
echo Close any applications using that disk before continuing.
echo.

powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "& { $image = '%IMAGE%'; $diskPath = '\\.\PhysicalDrive%DISK_INDEX%'; $bytes = [System.IO.File]::ReadAllBytes($image); $stream = New-Object System.IO.FileStream($diskPath, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Write, [System.IO.FileShare]::None); try { $stream.Write($bytes, 0, $bytes.Length); $stream.Flush($true) } finally { $stream.Close() } ; Write-Host 'Gemini OS image written successfully.' }"

if %errorlevel% neq 0 (
    echo.
    echo Error: writing the installer image failed.
    pause
    exit /b 1
)

echo.
echo Installation complete.
echo You can now boot the target machine from the written disk.
pause
