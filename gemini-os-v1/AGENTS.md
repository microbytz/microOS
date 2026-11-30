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
  `win32/mk_crtest.py` (CRTEST.EXE), `win32/build_pe.py` (PE wrapper builder).
- After rebuilding `posix/WINEBOX.ELF`, run `tools/patch_winebox_snap.py` to
  regenerate `app_file_144` in apps_snapshot.c, then recompile
  apps_snapshot.o and relink (the .o is what actually ships).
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
