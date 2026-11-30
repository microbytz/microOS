# Gemini OS Roadmap

This roadmap focuses on the changes that will make Gemini OS feel closer to a real, usable operating system instead of a demo desktop.

## Current strengths

- Bootable BIOS image and ISO release path.
- GUI desktop with windows, taskbar, start menu, and app launchers.
- Filesystem layer with persistence hooks.
- Process and syscall infrastructure.
- Early networking stack in the repository, even if currently disabled in the build path.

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

### Completed

- P0 process and syscall scaffolding: user-mode process creation exists, syscall pointer checks are in place, and the ring-3 smoke test is enabled.
- P0 persistence: settings save/load, user profile storage, and editor/notepad autosave are implemented.
- P0 shell: history, tab completion, file navigation, app launching, and batch execution are implemented.
- P0 crash visibility and recovery: panic handling, log viewing, task manager, terminate, and restart paths are present.
- P1 settings center: mouse, sound, display, timezone, startup app, and volume controls are implemented.
- P1 file workflow: explorer details view, file dialogs, file type associations, copy/move/delete, recycle-bin behavior, and explorer-to-explorer drag-and-drop are implemented.
- P1 editor and notepad: undo/redo, search, save prompts, autosave, and clipboard shortcuts are implemented.
- P1 clipboard and terminal: global clipboard support, terminal copy/paste shortcuts, file-dialog clipboard shortcuts, and calculator clipboard shortcuts are implemented.
- P1 task manager: selected-window terminate and restart actions are implemented.
- P1 calculator: mouse button input and a visible history list are implemented.

### Still Left

- Full hard process isolation and a complete CPL=3 app model.
- Additional overwrite and destructive-operation confirmations beyond the existing delete flow.
- Window snapping and resizing polish.
- Minor UI cleanup and other future quality-of-life tweaks.

### How To Test

- Run `.\build.bat` and confirm it finishes successfully.
- Run `.\run.bat` and confirm the OS boots to the desktop without panicking.
- Open the terminal and test command history, tab completion, `run <file>`, and clipboard shortcuts.
- Open Settings and change mouse speed, volume, timezone, startup app, and display resolution, then reboot and confirm the values persist.
- Open Explorer, double-click text and BMP files, and confirm they open in the correct app.
- Open two Explorer windows and drag a file from one window into the other, then confirm the file moves.
- Open the file dialog from the Start menu, test navigation, open, save, filename typing, and clipboard paste.
- Open Calculator, click the buttons with the mouse, and confirm the history list updates after calculations.
- Open Notepad and Editor, test autosave, undo/redo, and clipboard copy/paste.
- Open Task Manager, terminate a window, then restart a selected window.
