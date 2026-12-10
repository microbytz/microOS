# Gemini OS — build/run notes

## Build
- `build.bat` is the authoritative build: compiles all kernel objects with
  `gcc -m32 -ffreestanding -mgeneral-regs-only -mno-80387 -DNETWORK_ENABLED`,
  links `kernel.tmp`, produces `kernel.bin` via `objcopy -O binary -j .text`,
  computes `KERNEL_SECTORS = ceil(kernel.bin / 512)`, assembles
  `stage2.bin`/`boot.bin` with `nasm -DKERNEL_SECTORS=<n>`, concatenates
  `boot.bin + stage2.bin + kernel.bin -> os-image.bin`, pads to 33553920 -> `os-image.img`.
- **CRITICAL**: `stage2.bin` bakes the kernel sector count at assembly time.
  If `kernel.bin` grows and you repack without reassembling stage2, the
  bootloader silently drops the kernel tail — `.data`/`.rodata` near the end
  of `.text` (e.g. `icons[]` in desktop.c) reads as zeros at runtime.
  Symptoms seen: all desktop icons snapping to (24,24) with empty names.
  ANY manual repack must re-run nasm for stage2 AND boot with the current count.
- `cmd /c copy /b` does not work through git-bash (`/c` is mangled) — use
  `cmd //c "copy /b ..."` or concatenate files in Python.

## Run / verify
- QEMU: `"C:\Program Files\qemu\qemu-system-x86_64.exe" -m 256M -drive file=os-image.img,format=raw -vga std -display sdl -serial file:serial.log -monitor none -qmp tcp:127.0.0.1:4444,server,nowait`
- QMP on 127.0.0.1:4444: send `{"execute":"qmp_capabilities"}` then
  `{"execute":"screendump","arguments":{"filename":"x.ppm"}}` for screenshots.
  Kill QEMU before repacking the image — it holds locks on os-image.*.
- Full suite takes ~4-5 min under TCG. Watch serial.log for markers:
  `DLLTEST: add=5 mul=20 ver=42 msg=gemdll says hi`, `CRTEST: PASS`,
  `THR: PASS`, `WINTITLE: Unbenannt - Editor` (ReactOS notepad),
  `WINEBOX: loaded CALC.EXE base=400000` (ReactOS calc + libgmp/libmpfr DLLs).
- Expected noise (not regressions): `RSNET: connect err errno 111`,
  `APPGET: download failed`, DNA/.NET socket crash — no local test server.

## Compatibility layer map
- `posix/winebox.c`: PE32 loader, DLL module registry (wb_mod_t), import
  binding (loaded-DLL exports -> builtin shims -> unimpl thunk), Win32 shims,
  builtin controls (EDIT/STATIC/BUTTON), msvcrt wide-char APIs, in-memory
  registry (advapi32), GUI bridge.
- Builtin control WM_PAINT handlers MUST clear `need_paint` — otherwise the
  message pump reposts WM_PAINT forever -> visible screen flicker.
- `u_DefWindowProcA/W` validates WM_PAINT (BeginPaint/EndPaint equivalent).
- `SYS_GUI_SET_TITLE` (77) propagates SetWindowTextA/W to the native title bar.
- 0x0-sized top-level CreateWindow falls back to usable defaults.
- PE test generators: `win32/mk_dlltest.py` (GEMDLL.DLL + DLLTEST.EXE),
  `win32/mk_crtest.py` (CRTEST.EXE), `win32/mk_cproctest.py` (CPTEST.EXE —
  CreateProcess/wait/exit-code test), `win32/build_pe.py` (PE wrapper builder).
- WINEBOX link recipe (no script — run by hand):
  `gcc -m32 -ffreestanding -nostdlib -fno-stack-protector -fno-pic
   -mgeneral-regs-only -mno-80387 -O2 -Ilibc -Iposix -c posix/winebox.c -o posix/winebox.o`
  `ld -m i386pe --image-base 0 -T tools/posix.ld posix_build/crt0.o posix/winebox.o
   posix_build/compat.o posix_build/cpp_support.o posix_build/setjmp.o posix_build/eh.o
   posix_build/ehbegin.o posix_build/ehend.o posix_build/eh_support.o posix_build/fpbits.o
   posix_build/libc.o -o posix_build/winebox.tmp.exe`
  `objcopy -O elf32-i386 posix_build/winebox.tmp.exe posix/WINEBOX.ELF`
  `posix_build/fpbits.o` comes from `libc/fpbits.asm` (nasm -f win32) —
  x87 asm __fixdfdi/__floatdidf/__truncdfsf2; needed because the mingw
  install is x86_64-only and its libgcc.a is the wrong machine type.
  Symbols need THREE leading underscores in nasm (PE decoration adds one
  to the C-level __fixdfdi).
- After rebuilding `posix/WINEBOX.ELF` (or any posix/ payload), run
  `python tools/patch_winebox_snap.py` (optionally "GUEST=posix/HOST" pairs)
  to patch apps_snapshot.c, then recompile apps_snapshot.o and relink.
  The tool resolves the guest name -> app_file_* array DYNAMICALLY —
  array indices shift whenever build_apps.py re-enumerates posix/, so
  never hardcode an index (patching app_file_144 blindly once overwrote
  WHICH.ELF and left WINEBOX.ELF stale — tests then ran the OLD binary).
- Win32 process creation: `CreateProcessA/W` spawns a fresh WINEBOX.ELF
  process via SYS_SPAWN with the resolved PE path + args as its argline
  (child = real process isolation). Handles live at WB_H_PROC (0x3000+i,
  8 slots) and dispatch through wb_wait_obj -> SYS_WAIT exactly like
  thread handles (0x6000+tid). GetExitCodeProcess caches the exit code
  per handle (SYS_WAIT reaps once; STILL_ACTIVE=0x103 while running).
  TerminateProcess uses kill(pid, 0) — the sig-0 legacy terminate.
  CloseHandle on a process handle only releases the slot (child keeps
  running); on a thread handle it is a no-op success. pi[1] (hThread) is
  a pseudo-handle 0x6000+pid — waiting on it happens to wait for the
  child since SYS_WAIT is pid-keyed, but it is NOT a real thread object.
  _spawnvp/_spawnve/_cwait/system/_wsystem/WinExec/ShellExecuteA/W all
  route through the same wb_spawn_child path (.exe -> fresh WINEBOX,
  anything else -> direct ELF spawn).
  Verified by CPTEST.EXE: `CPTEST: PASS` (child CRTEST.EXE runs, its own
  `CRTEST: PASS` double-prints through the shared console — expected).
- Debugging winebox behavior end-to-end: guest memory can be dumped via
  QMP `human-monitor-command` `pmemsave 0 268435456 gs.bin` — payload
  files sit contiguously in PMM RAM, so the exact bytes of any /APPS
  file can be byte-compared against the host copy to prove what the
  guest is really running (this is how the stale-winebox red herring
  was eliminated).
- NEVER pipe a build step into `head`/`grep` and then chain `&& echo OK`
  off it — the pipe's exit status is the LAST command's (head/grep), so a
  failing gcc/ld still prints OK and the chain links STALE objects.
  `gcc ... | head -20 && echo COMPILE_OK` masked a winebox compile
  failure (conflicting types in duplicated accelerator shims) for a full
  boot cycle: winebox.o stayed days-old while every later stage rebuilt
  around it. Redirect stderr to a file (`2>err.txt; echo $?`) or check
  `${PIPESTATUS[0]}`, and byte-verify a marker string in the final
  kernel.bin before booting (`python -c "print(b'MARK' in open('kernel.bin','rb').read())"`).
  Related: when implementing a shim, grep for EXISTING implementations
  first — winebox.c already had a full accelerator-table implementation
  (u_LoadAcceleratorsA via wb_res_get + real TranslateAccelerator
  translation); adding stub duplicates caused the compile conflict above.
- Region shims (CombineRgn/GetRgnBox/OffsetRgn/SelectClipRgn) must return
  region-type codes (1=NULLREGION, 2=SIMPLEREGION), NOT booleans — FLTK's
  clip-empty test branches on `CombineRgn(...)-1`; returning 1 unconditionally
  made every clip read as empty and the D+ viewport drew nothing.
- `wb_dc_text` rasterizes `posix/wb_font.h` (8x8 table extracted from gui.c's
  `font[256][8]`) into memDC pix buffers. FLTK double-buffers everything —
  dropping memDC text silently blanks all app text.
- `g_GetTextMetricsA` must return consistent tmHeight/tmAscent/tmDescent —
  FLTK computes line height as ascent+descent; tmAscent=0 collapsed D+'s
  lines to ~2px of smeared overlap.
- `u_PeekMessage*` honors PM_NOREMOVE (FLTK peeks without popping);
  `k_MsgWaitForMultipleObjects` pumps native input/timers and wakes on a
  queued message (WAIT_OBJECT_0+n), not just handle signals.
- POSIX app relink recipe: `ld -m i386pe --image-base 0 -T tools/posix.ld`
  — `--image-base 0` is REQUIRED; the default PE base (0x400000) gets
  subtracted from vaddrs, landing LOAD segments at 0x7c40000 <
  USER_BASE_ADDR → `elf_parse` rejects the binary and it launches nothing.
- Networking: QEMU needs `-nic user,model=rtl8139` (default e1000 is
  unsupported — `RTL8139: PCI device not found`). Gateway = 10.0.2.2.
  Host HTTP test server: `python -m http.server 80 --directory srvroot`.
- tcp.c FIN handling: on in-order FIN the conn moves to TCP_CLOSE_WAIT but
  MUST stay `in_use` until rx_buf is drained — freeing the slot instantly
  orphaned the response body ("Body was empty" in D+). tcp_poll reaps
  CLOSE_WAIT conns once rx_len == 0; tcp_close also sends FIN in
  CLOSE_WAIT. Winebox also has real `getaddrinfo`/`freeaddrinfo`/
  `getnameinfo` (dotted-quad fast path + SYS_SOCK_DNS fallback) — D+ uses
  getaddrinfo, NOT gethostbyname.
- D+ startup navigation: fs_snapshot.c injects `/APPDATA/.dplus/dplus.cfg`
  (`start_page=http://10.0.2.2/` key=value format) — auto-navigates on
  boot, no input injection needed. Verified rendering a local page
  end-to-end through winebox->WinSock->tcp.c->rtl8139->slirp->host.
- QMP input injection (tools/qmp_dplus.py): `mouse_move` is one PS/2 packet
  per call, deltas clamped to +-127 by QEMU (long moves get CLIPPED, not
  split — chunk them). QMP dy is in SCREEN orientation (+y = down); QEMU
  negates for the PS/2 byte. OS scales each int8 delta by
  (mouse_speed+1)/5 = 9/5 = 1.8x (user_profile.c mouse_speed=8). Clamp the
  cursor to (0,0) first (10x move(-127,-127)), then track position
  yourself. Buttons DO generate their own packets — no motion-flush
  needed; wiggling during button-down triggers window drags.
- Interaction quirks seen (app-level, not OS): D+ ctrl-a opens its Find
  bar and steals keyboard focus until Escape; first click on an unfocused
  window raises it, a second click focuses the widget; 'end'/'home' keys
  unreliable in the URL field; keystrokes are dropped while D+ is busy in
  a pending navigation ("Contacting host" state can take ~30s to timeout
  on a bad URL — app wedges, not input loss). Verified working: precise
  cursor placement, window raise by title click, widget clicks, chars
  into URL/Find fields, Enter -> Nav_open_url -> real fetch/error render.
- ARP retry path is real-time paced: `arp_request` rate-limits on
  `timer_ticks` (~18.2 Hz BIOS-default PIT — NEVER reprogrammed, see
  linux.c LIN_TICK_HZ), one wire request per target per
  ARP_REQUEST_MIN_TICKS (24 ticks ~1.3 s). `arp_pending_note` runs BEFORE
  the rate-limit early-return so suppressed retransmits still arm the
  reply gate; a full pending list evicts the oldest marker. `ip_poll`
  paces retries on timer_ticks too (IP_ARP_RETRY_TICKS=24, 8 attempts
  ~10 s budget) — pacing on poll-call counts burned all 8 attempts in
  well under one tick, and a call-counter throttle suppressed every
  retransmit so a single lost request/reply dropped the connection
  (`IP: drop dst=... (ARP unresolved)` on the second+ connection).
  Verified: D+ startup nav + link click -> page2.html fetch/render with
  no unresolved drops.
- TCP retries are real-time paced too: `tcp_conn_t` carries `syn_tick`
  (SYN retry every TCP_SYN_RETX_TICKS=36 ticks ~2 s, cap 8) and
  `retx_tick` (established-data retx every TCP_RETX_TICKS=18 ticks ~1 s,
  cap TCP_RETX_MAX=4). Both were previously poll-call counters — the
  ~18.2 Hz PIT is the only sane time base in-kernel; poll counts burn
  out in <<1 tick. http.c/dns.c timeouts remain poll-count paced but
  with huge budgets (functional, just imprecise).
- FS layout: FS_META_LBA=57344 (28MB mark). kernel.bin ends ~LBA 49561
  (49556 sectors) leaving ~3.9MB headroom; FS data region ~4.1MB.
  build.bat hard-fails if KERNEL_END_SECTOR >= 57344.
- On-device C toolchain (TCC): `posix/TCC.ELF` is TinyCC 0.9.27 compiled
  natively for Gemini (sources in vendor/tcc-0.9.27, stubs in
  posix/tcc_compat.c). Support files ship flat in /APPS per
  vendor/tcc-0.9.27/config.h: CONFIG_TCCDIR/CRTPREFIX/LIBPATHS/
  SYSINCLUDEPATHS all ="/APPS" — headers from posix_build/tccinc/*.h ->
  posix/*.H, sys/*.h -> posix/sys/ (build_apps.py injects whitelisted
  posix/ subdirs one level deep under /APPS), plus crt1.o/CRTI.O/CRTN.O,
  libc.a (libc_e+setjmp_e+ctorlist_e), LIBTCC1.A.
- kernel.c tcctest_tick: at tick>=500 writes /APPDATA/TCHELLO.C, runs
  `TCC.ELF -static /APPDATA/tchello.c -o /APPDATA/tcout.elf`, then execs
  the output. Verified: `TCC: on-device compile ok, 40+2=42`.
  -static is REQUIRED — elf.c rejects PT_INTERP, which tcc emits
  whenever static_link==0.
- PE->ELF objcopy rel32 pitfall: COFF keeps 0 in call/jmp displacement
  fields; ELF R_386_PC32 uses the field as the addend, so converted
  objects overshoot call targets by +4 (crash: call c_start lands 4
  bytes into the prologue, ebp=0 -> user read of page 8, CR2=0x8).
  FIX: run `python tools/fix_elf_rel32.py <obj-or-archive>` after every
  PE->ELF conversion of objects that tcc will link (crt1.o, libc.a
  members). Tools note the -4 for e8/e9 opcodes only.
- libc/ctorlist.c: provides `__CTOR_LIST__` (asm-labeled, no PE '_'
  prefix) for tcc-linked binaries — PE ld synthesizes it, tcc does not;
  libc.c's c_start ctor loop reads [1..] until NULL so {0,0} is a valid
  empty list.
- winebox msvcrt additions for win32-compiler-class apps: strtod,
  _strlwr, _lock/_unlock (no-op, single-threaded), _spawnvp/_cwait
  (ENOENT stubs), data exports _acmdln/_fmode/_winmajor/__initenv.
- winebox process/sync/registry/comdlg32 round (post-CPTEST):
  - CreateProcessA/W honors STARTF_USESTDHANDLES: STARTUPINFO std handles
    (dwFlags@44, hStdInput@56, hStdOutput@60, hStdError@64) are resolved
    through wh_get and grafted onto the child via spawn3/SYS_SPAWN3 (all
    three std fds). Without the flag the child gets the console defaults.
  - SYS_SPAWN3 (80) = SYS_SPAWN2 + stderr graft. It is a SEPARATE number
    on purpose: the 5th syscall arg travels in edi, and prebuilt spawn2
    binaries leave garbage there — SYS_SPAWN2 must never read edi.
    Userspace reaches it via __syscall5/spawn3 (libc). edi-as-arg5 is an
    established pattern — the GUI syscalls already used it via winebox's
    own local __syscall5 (now unified into glibc_min.h).
  - CloseHandle frees mutex/event/semaphore slots (0x7100/0x7200/0x7300
    ranges) — previously they leaked their 16-entry tables.
  - system()/_wsystem: writes the command to /APPDATA/WBSYSTEM.TMP and
    runs `busybox sh file` through a fresh WINEBOX when BUSYBOX.EXE is
    present (kernel argv splitting is whitespace-only — quoted shell
    commands CANNOT survive spawn argv; the script file is the workaround).
    Falls back to first-token direct exec without busybox.
  - Registry persistence: reg_keys/reg_vals serialize to
    /APPDATA/WINREG.BIN (magic 'WREG' v1) at winebox exit, loaded at
    startup. Save is MERGE-on-write, not verbatim: concurrent winebox
    processes all flush at exit and a raw overwrite lets a later-exiting
    process clobber keys it never knew (the autotest burst runs a dozen
    at once — REGTEST caught this). Keys/values are append-only so the
    union merge is correct; per-key+name the in-memory copy wins.
    The write itself is atomic via per-pid temp file + rename
    (WR%04X.TMP -> WINREG.BIN): a direct O_TRUNC write leaves the hive
    zero-length for the whole save, and a concurrent saver merging in
    that window reads an "empty" hive then clobbers the completed one —
    this made REGTEST flaky (passed with printf-instrumented builds
    whose serial output spaced the saves apart, failed without).
    Residual accepted risk: a saver that reads generation N while
    another commits N+1 can still clobber N+1-only keys — microsecond
    window, no locking exists.
    CRITICAL: RegCloseKey must NOT clear the slot's used flag — registry
    keys are persistent objects, and the slot table IS the key store (it
    is what the hive serializes). Closing a handle that deleted the key
    made every write evaporate at hive-save time (REGTEST caught this).
    Slots are never recycled within a session (24 keys/64 values max).
  - Runtime test PEs: win32/mk_gaptests.py builds REGTEST1/REGTEST2
    (cross-process hive round-trip — REGTEST2 launches from gaptest_tick
    only after REGTEST1's process exits, since the hive flush happens at
    process exit; fixed tick counts are a race under TCG) and PIETEST
    (CreatePipe + STARTF_USESTDHANDLES inheritance — child CRTEST.EXE
    stdout grafted onto the pipe, parent scans for "CRTEST").
  - ole32: base set predates this round; added CoInitializeEx,
    CoTaskMemAlloc/CoTaskMemFree.
  - comdlg32 GetOpenFileName/GetSaveFileName A+W: REAL modal picker built
    from winebox's builtin controls (LISTBOX of the initial dir + filename
    EDIT + OK/Cancel), driven by an internal GetMessage/DispatchMessage
    loop. OPENFILENAME x86 offsets: lpstrFile@28, nMaxFile@32,
    lpstrInitialDir@44. lpstrFilter IS honored: ';'-separated globs
    with * and ?, case-insensitive ("*.C;*.H"). Deterministic self-test
    hook: if lpstrFile is pre-seeded with "@AUTO" the picker selects row 0
    and accepts through the real WM_COMMAND handlers (LB_SETCURSEL ->
    LBN_SELCHANGE -> edit fill -> OK -> path resolution) — only native
    input delivery is bypassed, and that is covered by the D+ QMP tests.
    Verified: DLGTEST: ret=1 file=C:\TCHELLO.C.

## winebox round 2 (stderr/system/solitaire)
- SYS_SPAWN3 (80): three-fd grafting (stdin/stdout/stderr) via the EDI
  fifth-syscall-arg path. Separate syscall number because prebuilt
  SYS_SPAWN2 binaries leave garbage in EDI — the old ABI is untouched.
  libc __syscall5/spawn3; CreateProcess hStdError grafts through it.
  ERRTEST.EXE proves stream separation: ERRTEST: PASS with scan positions
  o1=110 e1=0 e2=1 (OUTMARK at byte 109 of the stdout pipe after the
  child winebox's own ~110 bytes of banner noise — pipe reads must scan,
  never assume offsets).
- system() through busybox sh works but is FLAKY boot-to-boot — passes
  some boots end-to-end (SYSTEST: PASS rc1=0 rc2=0 incl. pipe semantics),
  hangs in others inside busybox-w32 under winebox. Treat as
  app-compat-in-progress, not a regression signal.
- errtest.asm is EDITOR-CLOBBERED in this workspace (an open editor
  buffer keeps reverting writes; mtime lies). errtest3.asm is the real
  source — mk_gaptests.py builds ERRTEST.EXE from errtest3.bin.
- ReactOS solitaire (posix/SOL.EXE + posix/CARDS.DLL, from the 0.4.15
  live ISO) is the first real-app gap-finder. kernel.c gaptest_tick
  launches it at tick 150 INDEPENDENTLY of the test-burst stages (the
  busybox SYSTEST wedge can freeze the whole kernel mid-burst — a late
  launch loses every iteration with it). SOLTEST: launched tick= hex.
  sol.exe does NOT statically import cards.dll — it LoadLibrarys it at
  runtime inside the main window's WM_CREATE (winebox WM_CREATE dispatch
  is synchronous inside CreateWindowEx, so cards.dll load evidence in
  serial proves the custom wndproc chain works end-to-end).
  Shims added for it: LoadBitmapA/W (REAL per-module PE resource walk
  wb_modres_find type->id->lang -> DIB->ARGB decode — cards.dll has 68
  bitmaps 72x112 8bpp sz=9128, all 68 verified loading in-guest via
  SOLTRACE), rect helpers (Copy/Inflate/Offset/Intersect/PtInRect),
  lstrcpyW/lstrlenA/wvsprintfA/DrawIconEx-stub/CheckRadioButton/
  SetWindowLongA, gdi CreatePatternBrush/ExcludeClipRect/SetBrushOrgEx
  stand-ins. Accelerators needed NOTHING new — winebox already had a
  full implementation (wb_res_get LoadAcceleratorsA + real
  TranslateAccelerator translation); only TranslateAcceleratorW was
  missing. tools/solgap.py diffs any PE's imports vs the shim table.
  Solitaire windowing facts (round 3): WinMain CreateWindows its main
  window at 0x0 with style WS_OVERLAPPEDWINDOW (no WS_VISIBLE) and
  relies on real Windows clamping initial placement up to ptMinTrackSize
  from its WM_GETMINMAXINFO handler — winebox now implements that clamp
  (want_minmax in u_CreateWindowExA: captioned overlapped 0x0 windows
  get a nonzero native birth size, then a post-WM_CREATE WM_GETMINMAXINFO
  query + MoveWindow to the exact min track size). RegisterClassW plain
  uses WNDCLASSW indexing (no cbSize: proc=p[1] menu=p[8] name=p[9])
  vs Ex (proc=p[2] menu=p[9] name=p[10]) — the layouts differ by the
  cbSize field.
- SOLTRACE instrumentation (winebox.c, keep until solitaire is fully
  interactive): prints CreateWindowEx top-level cls/title/xywh/style,
  RegisterClassExA name/proc, LoadBitmap id hit/miss, first GetMessageW,
  mintrack sizes. grep serial.log for SOLTRACE.
- Boot time grew a lot: the kernel is now ~26MB (51k+ sectors) because
  SOL.EXE+CARDS.DLL ride in the snapshot — the stage2 BIOS sector loop
  prints a dot per 16 sectors (~3235 dots, ~6-7 min under QEMU) before
  the OS banner. Expected, not a hang. build.bat hard-fails past
  FS_META_LBA 57344.
- TCG starvation, not stalls: with the full test burst running, a
  winebox GUI process can take MINUTES of wall time to make progress —
  sol.exe sat silent for ~10 min then suddenly walked its entire
  bitmap-load sequence. Never conclude a hang from silence alone;
  check qemu CPU% and serial growth first.
- Boot time grew a lot: the kernel is now ~26MB (51k+ sectors) because
  SOL.EXE+CARDS.DLL ride in the snapshot — the stage2 BIOS sector loop
  prints a dot per chunk for minutes before the OS banner. Expected,
  not a hang. build.bat hard-fails past FS_META_LBA 57344.
- `-display none` kills QMP input injection entirely: mouse_move commands
  are accepted but the cursor never moves and screendumps are
  pixel-identical. `-display sdl` (even unfocused/minimized) makes
  injection work. Always boot with SDL for interactive verification.
- PMM quadratic wedge (fixed): pmm_alloc_pages originally restarted its
  bitmap scan at page 1 on EVERY call. sysimp_sbrk allocates one page at
  a time, so after N pages were in use each sbrk cost an N-page scan —
  O(n^2) degeneration that froze the whole OS mid-test-burst under TCG
  (clock stopped, screendumps pixel-identical, IF=0 spin inside the scan
  loop, caught live via QMP info registers at EIP in pmm_alloc_pages).
  Fixed with a roving cursor (resume scan at last allocation point).
  The "busybox flake" freeze was never busybox — it was this.
## winebox round 5 (solitaire RENDERS) + host/boot infrastructure
- WM_NCCREATE + CREATESTRUCT (the black-client root cause): winebox sent
  only WM_CREATE with the RAW lpCreateParams as lParam. Real Windows sends
  WM_NCCREATE(0x81) then WM_CREATE, both lParam = CREATESTRUCT* whose first
  field is lpCreateParams. Object-oriented toolkits (J Brown cardlib in
  ReactOS solitaire) stash their `this` in WM_NCCREATE via
  SetWindowLong(hwnd, 0, ...) — without it every message hit a dead
  wndproc: window visible, menu/status bar fine, but the card window
  painted nothing. ALSO: Get/SetWindowLong must map idx 0 (cbWndExtra
  slot) AND -21 (GWL_USERDATA) to the per-window udata field.
- g_bmp_create size cap: cardlib draws cards from a single-row atlas
  bitmap — 68 cards x 72px = 4896px wide. The cap was 4096 so atlas
  creation silently failed, SelectObject never set pix, and every card
  BitBlt no-oped while small bitmaps (placeholder sinks) worked. Symptom:
  green table + empty foundation slots render, zero cards. Cap now 16384.
- WHPX is BROKEN for this OS — do not use: interrupts get dropped
  ("whpx: injection failed, MSI ... lost (c0350005)") and qemu then dies
  with "WHPX: Unexpected VP exit code 4" at a deterministic guest point
  (first heavy ring-3 execution, mid-taskwarrior). TCG only.
- qemu process management on this Windows host: (1) the shell runner kills
  child processes via job object — launch qemu DETACHED
  (creationflags 0x8|0x200) or it dies with the shell; (2) `cmd /c start`
  launches die instantly for unclear reasons — use python Popen detached;
  (3) host memory pressure (8GB total, IDE uses >1GB) thrashes qemu to
  ~5% cpu — SetPriorityClass(HIGH_PRIORITY_CLASS=0x80) on the qemu pid
  fixes it dramatically; (4) -m 128M is enough (MAX_MEM_MB=128).
- Lean validation boot: tools/build_lean_snapshot.py generates an
  apps_snapshot.c with ONLY WINEBOX.ELF+SOL.EXE+CARDS.DLL -> kernel.bin
  26MB->4.4MB, boot-to-solitaire ~90s instead of 15-20min. Full chain:
  `bash tools/rebuild_lean.sh` (winebox->ELF->snapshot->kernel->image,
  all with explicit rc checks). NEVER boot qemu while rebuilding — it
  locks os-image.img. The full snapshot regenerates any time with
  `python tools/build_apps.py`.

## winebox solitaire round 6 � interaction validated (click + drag)
- Click-to-deal WORKS end-to-end: clicking the stock pile turns a waste card
  (QMP mouse injection -> PS/2 -> winebox capture/hittest -> cardlib logic).
- Drag WORKS: press on waste card picks it up (revealing the card beneath �
  correct Klondike logic), drag card renders at cursor position, invalid drop
  snaps back. Verified via before/after screendump diffs.
- KNOWN POLISH: drag-erase leaves fragment artifacts � successive positions
  of the drag image don't erase cleanly. cardlib's drag redraw depends on
  ExcludeClipRect (currently a no-op stub returning SIMPLEREGION) plus
  invalidate/validate ordering; artifacts are cosmetic, game logic is correct.
- Input injection ONLY works with `-display sdl`/default � `-display none`
  silently drops all mouse events (cursor never moves, dumps pixel-identical).
- Reference cardlib/cardwindow sources (ReactOS 0.4.x era, J Brown cardlib)
  live in refs/cardlib/ for debugging � untracked, re-downloadable.

## winebox solitaire round 7 � BitBlt raster ops + menu validation
- g_bitblt now implements the classic ternary ROPs (SRCPAINT/SRCAND/
  SRCINVERT/SRCERASE/NOTSRCCOPY/DSTINVERT/MERGEPAINT) via wb_rop() for
  memory-DC destinations (read-modify-write on dst->pix). Previously EVERY
  blit silently degraded to SRCCOPY � card compositing uses mask+image
  SRCAND/SRCPAINT pairs, so this was a first-order correctness gap.
  Window-DC destinations still fall back to copy semantics (framebuffer is
  write-only through the syscall; cardlib composites mdc->mdc so the real
  paths are covered).
- VALIDATED via QMP: menu bar fully works � clicking 'Spiel' opens the
  dropdown (Karten geben/Undo/Deckblatt/Optionen/Beenden render correctly),
  clicking 'Karten geben' triggers a complete re-deal. A fresh deal repaints
  pixel-perfect with zero artifacts.
- REMAINING: drag-erase still leaves fragment trails (ROP support alone
  didn't cure it � the drag erase path needs further diagnosis, possibly
  window-dc ROPs or invalidate-region handling). Double-click-to-foundation
  untested (QMP click timing too slow for WM_LBUTTONDBLCLK).
- Per-message SOLTRACE now gated behind wb_trace_msg=0 (off by default).
