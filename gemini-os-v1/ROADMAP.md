# Gemini OS Roadmap

## Agreed development order

1. System stability. Verify process isolation, enforce ELF segment write permissions, test syscall pointer validation, and exercise crash recovery.
2. Gemini SDK. Define stable APIs for graphics, files, sound, and networking, then provide language bindings and examples.
3. Networking. Enable and test the NIC, IP configuration, DNS, and an end-to-end network application.
4. Desktop polish. Improve window handling, keyboard navigation, and file workflows using existing desktop features.
5. App store. Establish package manifests, installation and removal, and app discovery.
6. Developer tools. Build Gemini Studio around the SDK, with editing, building, running, and debugging workflows.

## SDK progress

The C and C++ SDK lives in `sdk/include/gemini/` and exposes graphics, input,
sound, timing, files and IPv4 client sockets. `SDKDEMO.ELF` exercises the
interfaces in QEMU. See `sdk/README.md` for usage and limitations. C++ and Rust wrappers are available. The C SDK also exposes server,
datagram and TLS calls. See [PLATFORM_GUIDE.md](PLATFORM_GUIDE.md) for limits.

The process model includes separate page tables, user-mode fault handling and ELF segment write permissions. See the status section for completed work and remaining gaps.

This roadmap focuses on the changes that will make Gemini OS feel closer to a real, usable operating system instead of a demo desktop.

## Current strengths

- Bootable BIOS image and ISO release path.
- GUI desktop with windows, taskbar, start menu, and app launchers.
- Filesystem layer with persistence hooks.
- Process and syscall infrastructure.
- Active RTL8139 networking with DNS, HTTP, TLS and optional DHCP.

## P0: Usability foundation

These are the highest-value changes. Without them, the OS may look complete but still feel fragile or unsafe.

### 1. Real process isolation

Goal:
- Give each app its own address space.
- Stop one app from corrupting the whole system.

Why this matters:
- The current process model is useful for scheduling, but it is not enough for a trustworthy OS.
- App crashes should not take down the desktop or filesystem.

What to add:
- Per-process page tables.
- Kernel/user privilege separation.
- A user-mode loader for runnable apps.
- Safer syscall validation for pointers and lengths.

### 2. Persistent user state

Goal:
- Keep settings, files, and app state across reboots.

Why this matters:
- A usable OS has to remember who the user is, how they configured the machine, and what they were doing.

What to add:
- Saved desktop preferences.
- Per-user config storage.
- Autosave for editor and notepad apps.
- Better recovery for corrupted metadata.

### 3. Real shell experience

Goal:
- Provide a text-based workflow that is useful even when the GUI is closed or broken.

Why this matters:
- A shell is the fastest way to inspect the system, launch programs, and recover from problems.

What to add:
- Command history.
- Tab completion.
- File navigation commands.
- App launching commands.
- Basic scripting or batch commands.

### 4. Crash visibility and recovery

Goal:
- Make failures diagnosable instead of silent.

Why this matters:
- If the OS cannot tell the user what went wrong, it is much harder to trust.

What to add:
- Panic screen.
- Kernel log viewer.
- Process manager with terminate/restart actions.
- Safer fallback to text mode or recovery mode.

## P1: Daily-use quality

These features make the system feel like something people can actually live with.

### 5. Settings center

Goal:
- Centralize display, input, sound, date/time, and theme settings.

What to add:
- Screen resolution selector.
- Mouse speed and button settings.
- Volume control.
- Time and date configuration.
- Startup app preferences.

### 6. File workflow improvements

Goal:
- Make file handling feel familiar and reliable.

What to add:
- Real open/save dialogs.
- File associations by type.
- Rename, copy, move, delete confirmations.
- Better recycle bin behavior.
- Drag and drop between windows.

### 7. Better built-in apps

Goal:
- Turn the existing built-ins into dependable everyday tools.

What to add:
- Text editor with undo/redo, search, and save prompts.
- File explorer with search and details view.
- Notepad with autosave.
- Calculator with history.
- Terminal with copy/paste support.

### 8. Clipboard and input polish

Goal:
- Make interaction feel modern and efficient.

What to add:
- Clipboard copy/paste across apps.
- Keyboard shortcuts.
- Better mouse selection behavior.
- Window snapping and resizing improvements.

## P2: Platform growth

These are the features that make Gemini OS expand from a desktop into a platform.

### 9. Re-enable networking

Goal:
- Make networking an active feature, not just code in the tree.

What to add:
- NIC driver enabled in the build.
- DHCP or static IP setup.
- DNS resolution.
- HTTP download support.
- A simple network utility app.

### 10. App/package model

Goal:
- Install software without rebuilding the whole OS image.

What to add:
- Simple app manifest format.
- Package install/uninstall flow.
- App metadata and icons.
- Launchable programs from filesystem or package store.

### 11. Better security model

Goal:
- Prevent accidental or malicious damage.

What to add:
- File permissions that actually affect access.
- App permission prompts.
- Safer syscall checks.
- Read-only and protected system areas.

### 12. Hardware support expansion

Goal:
- Make the OS useful on more machines.

What to add:
- More storage and filesystem robustness.
- Better ACPI/power handling.
- Wider display mode support.
- Improved keyboard and mouse compatibility.

## Suggested milestone order

1. Process isolation and safer syscalls.
2. Persistent settings and shell.
3. Crash recovery and task manager.
4. File workflow polish.
5. Networking re-enable.
6. Package/app model.
7. Security and hardware expansion.

## Definition of "usable"

Gemini OS is approaching real usability when all of these are true:

- A bad app cannot crash the whole desktop.
- Files survive reboots reliably.
- The user can configure the system and have it remember those settings.
- The shell can launch apps, inspect files, and recover from problems.
- The system can report errors clearly.
- At least one network-powered workflow works end to end.

## Status

### Implemented

- Process isolation, ELF write permissions, syscall validation and crash recovery.
- Persistent settings, user profiles, autosave and shell history, completion and scripts.
- Desktop settings, file dialogs, associations, clipboard, editor, calculator and task manager.
- Window snapping, resizing, keyboard navigation and desktop preferences.
- RTL8139 and Intel E1000 networking, IPv4, TCP, UDP, DNS, HTTP, TLS and diagnostics.
- Optional DHCP leases with renewal, static fallback and a persistent boot policy.
- App Store catalog, signed GPK install, removal and versioned updates.
- SDK 1.2 C and C++ interfaces, plus existing Rust wrappers.
- Network consent and kernel enforcement of network and process-control permissions.
- Per-executable private storage with kernel access checks. Shared APPDATA remains writable for compatibility.
- Overwrite confirmation, per-dialog deletion confirmation and protected file moves.
- Gemini Studio editing, TCC builds, execution, output and cooperative debugging.
- ATA PIO, AHCI and NVMe polling storage, bounded waits and cache flushing.
- ACPI discovery for S5 shutdown and I/O reset, with legacy fallbacks.

### Remaining and limitations

- Fine-grained file permissions and per-file permission prompts remain open. Private
  directories are keyed by executable content, so rebuilding an app changes its directory.
- Studio supports explicit source checkpoints, stepping to the next checkpoint and
  displaying a supplied integer value. Arbitrary breakpoints, instruction stepping
  and automatic variable inspection remain open.
- Storage and NIC drivers have QEMU coverage. Physical hardware testing, broader
  device support and explicit selection on multi-controller systems remain open.
- ACPI support covers a limited S5 AML pattern and I/O reset registers. General AML,
  MMIO reset and broader firmware compatibility remain open.
- Store updates use staged artifacts and boot-time power-loss recovery. Filesystem
  metadata is not fully journaled, so broader crash consistency remains open.
- Broader interactive regression testing of permission dialogs, Studio and package
  installation remains useful.

See [PLATFORM_GUIDE.md](PLATFORM_GUIDE.md) for usage, limitations and tests.

### How to test

- Run `.\build.bat` and boot with `.\run.bat`.
- Run `python tools/test_dhcp.py` for DHCP and process permission checks.
- Run `python tools/test_package_sign.py` for signature acceptance and tamper rejection.
- Run `python tools/test_elf_permissions.py --validation --crash` after building.
- Run `python tools/test_dhcp.py --private`, `--update`, `--studio-debug`,
  `--ahci`, `--nvme`, `--e1000`, `--ctor` and `--debug` individually.
- Test desktop overwrite and delete confirmations and external-app network consent.
