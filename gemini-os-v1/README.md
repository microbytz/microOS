# Gemini OS

Gemini OS currently ships as two downloadable build artifacts:

- `gemini-os-v8.img` - a raw 48 MB disk image that can be written directly to a disk or mounted in a VM.
- `gemini-os.iso` - a BIOS-bootable ISO that uses the same disk image as its El Torito hard-disk boot image.

## Build

Run:

```bat
build.bat
```

That will compile the kernel, produce `gemini-os-v8.img`, and package `gemini-os.iso`.

## Roadmap

- See [ROADMAP.md](ROADMAP.md) for the prioritized list of next features to make Gemini OS feel like a usable OS.

## Run in QEMU

- `run.bat` boots `gemini-os-v8.img`
- `run_iso.bat` boots `gemini-os.iso`
- `run_installer.bat` boots `gemini-os-v8.img` with a blank second disk so you can test the GUI installer path

## Install To Real Hardware

- `install_disk.bat` writes `gemini-os-v8.img` directly to a selected physical disk on Windows.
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


### Startup and crash diagnostics

Run `run.bat` to launch the existing disk image. If it is missing, the
launcher builds it automatically. Run `run.bat --build` to rebuild first. The build and launcher leave other QEMU
instances running. If port 8080 is occupied, close the conflicting instance
or adjust the host forwarding port in run.bat.

Boot-time regression tests are disabled by default. To opt in for a test
build in Command Prompt, set `GEMINI_BOOT_SELFTESTS=1` before building.
These tests intentionally launch programs that can fault. Clear the variable
with `set GEMINI_BOOT_SELFTESTS=` for normal builds.

Serial output from run.bat is written to `serial.log`. The sustained
headless boot check is `python tools/test_runtime_boot.py`.

## Desktop rendering

The desktop composites changed regions in a back buffer and copies them to the
display. Full-screen composition remains available for startup, wallpaper changes
and recovery. If the back buffer cannot be allocated, rendering falls back to
the display buffer. Run `python tools/test_rendering.py` for the QEMU window
movement and terminal regression test (requires Pillow).

### Compositing and fonts

The desktop composites damaged screen regions from window backing buffers, clipping areas covered by higher windows. Window titles, desktop labels, the Start menu and clock use an antialiased 8x12 UI font. Application and terminal text retain their existing fixed-cell layout.

Run python tools/test_rendering.py with QEMU and Pillow installed to exercise the desktop. The rectangle subtraction test can be built with gcc -std=c99 tools/test_compositor_rect.c -o rect_test.

### Frame pacing

Desktop presentation and cursor updates are coalesced into slots at up to 50 frames per second. Idle frames are skipped. PIT channel 0 provides a 100 Hz clock while the existing OS timer and scheduler retain their BIOS-rate cadence. This is a software rate limit and does not synchronize to display refresh.

Run gcc -std=c99 tools/test_frame_pacer.c -o frame_pacer_test to build the pacing unit test.

### Blitting and visual effects

The compositor caches the wallpaper in native pixel format and uses bulk copies and packed 24-bit window blits. Desktop effects include window shadows, hover highlights, a Start menu fade, and scaled minimize, restore and maximize transitions. Animations use the frame clock and damage tracking.

Run python tools/test_desktop_effects.py for the QEMU effects regression test. The host pixel-copy tests and benchmark can be built with gcc -std=c99 tools/test_pixel_blit.c -o pixel_blit_test.

### Desktop polish (v6)

Open Control Panel > Desktop to cycle the accent and wallpaper or toggle high contrast, larger desktop chrome text and reduced motion. Preferences are saved to DESKTOP.CFG. Application content retains its own fonts and colors.

Use Ctrl+Esc to open Start, type to search, use Up/Down or Tab to select and Enter to launch. Alt+Tab cycles windows. Ctrl+Alt+Left/Right/Up snaps the focused window. Drag a title bar to an edge for a snap preview. Resize using window edges.

Hover over a taskbar tab for a preview. Click the clock to open notification history. In Explorer, click a breadcrumb to navigate, click Name/Size/Type to change sorting, right-click an item for actions, or use the arrow keys and Enter to select and open it. Shift+F10 opens the item menu; O, P and D choose its actions. Ctrl+Shift+N toggles notifications.

The build verifies the embedded application snapshot and kernel data. The boot loader reads larger blocks, and embedded applications and wallpaper are recreated in memory until edited. Boot self-tests remain available with GEMINI_BOOT_SELFTESTS=1.

### App Store

Start the local demo catalog with `python tools/serve_app_store.py`, then boot with `./run.bat` and search Start for **App Store**. Use Browse to find and install apps, and Installed to open or remove them. The Store manages single GEXE and ELF executables under /STOREAPPS. Existing command-line packages are managed separately.

The Store uses the same repository as the terminal commands. Use the default local QEMU repository for the demo and HTTPS for a public repository. A catalog uses the existing INDEX format, with one package name, executable filename and description per line. Prefix the description with [Utilities], [Games] or [Demos] to set its category. Tab switches views, Enter activates the first visible result, and Ctrl+D twice removes the first visible installed app.

Installed App Store apps appear in Start search and can be launched from the results. Older installs use their filename until reinstalled.
