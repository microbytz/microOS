# Gemini OS

Gemini OS currently ships as two downloadable build artifacts:

- `os-image.img` - a raw 16 MB disk image that can be written directly to a disk or mounted in a VM.
- `gemini-os.iso` - a BIOS-bootable ISO that uses the same disk image as its El Torito hard-disk boot image.

## Build

Run:

```bat
build.bat
```

That will compile the kernel, produce `os-image.img`, and package `gemini-os.iso`.

## Roadmap

- See [ROADMAP.md](ROADMAP.md) for the prioritized list of next features to make Gemini OS feel like a usable OS.

## Run in QEMU

- `run.bat` boots `os-image.img`
- `run_iso.bat` boots `gemini-os.iso`
- `run_installer.bat` boots `os-image.img` with a blank second disk so you can test the GUI installer path

## Install To Real Hardware

- `install_disk.bat` writes `os-image.img` directly to a selected physical disk on Windows.
- Run it as Administrator and double-check the disk index before confirming.
- This is the installer path for machines where you want Gemini OS on the internal drive instead of a USB stick.

## In-OS Installer

- Gemini OS also includes a GUI installer inside the desktop environment.
- Open `INSTALLER` from the desktop or start menu.
- It can clone the running Gemini OS disk onto a second ATA drive, which is the path we can test safely in QEMU with two disks attached.

## Hardware notes

- This release path is BIOS-only.
- For real hardware, use the ISO when you want a downloadable bootable release medium.
- The raw `.img` remains available if you want to write the OS directly to a disk device.
