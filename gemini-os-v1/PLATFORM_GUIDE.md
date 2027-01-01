# Platform development

## Network configuration

Static configuration remains the default. In the terminal run
`NETDIAG dhcp start` to request a lease. Use `NETDIAG dhcp status` to inspect
the state and `NETDIAG status` to see the address. `NETDIAG dhcp stop`
restores the previous configuration. Leases are renewed by rediscovery at
half their lifetime. An expired lease falls back to the previous configuration.
Use `NETDIAG dhcp on` or `NETDIAG dhcp off` to save the boot policy.
`NETDIAG dhcp policy` shows the saved selection. Start and stop remain temporary.

## Filesystem persistence

Normal file creation, write and deletion paths trigger `fs_sync()`, so user
files and configuration survive reboots. Boot-payload files are different:
unmodified embedded files are recreated from the kernel image on each boot instead of
consuming filesystem data sectors. Editing an embedded file makes that edited
copy persistent, and later boot injection preserves it. Deleting an embedded
boot payload records its original path in the read-only root file `$TOMBSTONES`,
so boot injection does not recreate it. Normal deletion still moves a copy to
`$RECYCLE`; permanent deletion removes the payload without keeping that copy.

## Application permissions

Desktop launches of external native executables ask for network access.
Choosing Yes grants network access for that process. Choosing No cancels
the launch. Bundled applications receive network access automatically.
Programs launched from the shell or built by Studio start without network
access unless they are bundled and their parent has network access.
Forked threads and processes inherit their parent's permissions. Executing a
new image clears network access. External scripts run with network access disabled.

The shared `/APPDATA` directory remains writable for compatibility. Use
`gk_private_dir` to obtain an app's private directory under `/APPPRIVATE`.
The kernel checks access using the executable's content hash, including for
inherited file descriptors. Rebuilding or updating the executable changes its
private directory. Identical executables share an identity. Fine-grained file
permission prompts remain future work.

## Signed packages

The package signing tool requires Python's `cryptography` package. Keep private
keys outside the repository. Provision one or more RSA public keys before
building the OS:

```bat
python tools/package_sign.py trust --public-key publisher-public.pem --output package_keys.h
python tools/package_sign.py pack --key publisher-private.pem --name HELLO --version 1.0 --output HELLO.GPK HELLO.ELF
```

The default trust file contains no publishers. Signed GPK packages use
RSA PKCS#1 v1.5 with SHA-256. Add `--requires OTHER.ELF` to declare an
existing dependency in `/APPS`. The manifest records the name, version and
dependencies. The installer rejects unsigned archives, invalid signatures,
missing dependencies and existing destination names.

The App Store accepts signed GPK files containing one executable. Name the
package after the executable stem, for example HELLO.GPK containing HELLO.ELF.
Use Update in Browse or Ctrl+U to install a newer version. Versions contain
one to four numeric components. Updates first save `<app>.PENDING` and a
fixed-size rollback version record in `/STOREVERS/<app>.BACKVER`. The
installed executable is then renamed to `<app>.BACKUP` and synchronized before
the pending copy is renamed into place and synchronized. Keeping those renames
in separate syncs avoids duplicate target entries if power is lost partway
through metadata writes. On the next boot an incomplete update rolls back to
the backup and rollback version, while a committed replacement is cleaned up.
Downgrades are rejected.

The local test server reads hello.gpk, keys.gpk and notes.gpk from
`store_packages` or the directory supplied with `--directory`. Provision the
publisher key in the OS build before installing. Set `GEMINI_STORE_PACKAGES`
to that directory for the Store regression test.

Direct executable downloads through APPGET retain the existing transport
policy and do not receive package signature verification.

## Gemini Studio

Build the OS and run `STUDIO.ELF` from the terminal. Studio edits
`/APPDATA/STUDIO.C` and builds it with `/APPS/TCC.ELF` into
`/APPDATA/STUDIO.ELF`. It saves build and run output in `STBUILD.TXT` and
`STRUN.TXT` under `/APPDATA`.

| Shortcut | Action |
| --- | --- |
| Ctrl+S / Ctrl+O | Save / reload |
| Ctrl+G / Ctrl+R | Build / run the last successful build |
| Ctrl+D | Toggle source and output |
| Ctrl+T | Start a debug run |
| Ctrl+L | Step to the next checkpoint while paused |
| Ctrl+X / Ctrl+Q | Resume or pause / stop the child |
| Ctrl+A / Ctrl+E | Start / end of line |
| Ctrl+B / Ctrl+F | Move backward / forward |
| Ctrl+P / Ctrl+N | Previous / next line |

Add `#include <gdebug.h>` and call `DEBUG_BREAK("value", value)` to stop at a
source checkpoint and display an integer. Use `DEBUG_POINT` to mark a checkpoint
that stops when stepping. SDK programs can use `gemini/debug.h` and
`GK_BREAK` / `GK_DEBUG_POINT`. Debugging requires explicit checkpoints and
values. Arbitrary breakpoints and automatic variable inspection are unavailable.

## SDK and hardware

SDK 1.2 includes debug and private-directory calls alongside TCP listener, UDP,
socket selection and TLS wrappers in `gemini/sockets.h`. Calls use negative
errno values and nonblocking retries. UDP must be bound to a nonzero port.
TLS uses one shared kernel session and requires RDRAND and a valid RTC date.
The canvas SDK also includes an optional scalable TrueType text module. Fast
initialization remains limited to trusted embedded or verified fonts because
the underlying stb_truetype parser is not inherently hardened against hostile
font data. `gk_ttf_validate()` and checked initialization bound the required
glyf/cmap structures and compound-glyph recursion, reducing malformed-font
risk without providing a formal memory-safety proof. The layout engine supports
UTF-8 cmap lookup, Latin ligatures, limited Arabic joining forms, simplified
RTL reordering and application-supplied ordered font-chain fallback. Zero-width
combining marks use simple horizontal centering over the preceding base glyph.
It is not full Unicode bidirectional/complex-script shaping: GPOS/anchor mark
positioning, vertical mark stacking, color emoji, other complex scripts and
hinting-aware output are unsupported. Small
glyphs use a bounded process-global cache (64 entries, at most 4096 coverage
bytes each), and up to four short shaped layouts are cached;
`gk_ttf_cache_clear()` can release that memory.

The desktop compositor renders into system memory and copies damaged regions
into a hidden Bochs VBE framebuffer page when the BGA interface is available.
It then updates the hardware Y offset, giving an atomic page flip without a
full-screen visible copy. If BGA virtual pages or the compositor back buffer
are unavailable, it falls back to ordinary damage copies. This is not GPU
acceleration: rendering and the presentation copy remain CPU work. The
compositor also polls the VGA vertical-retrace status bit before flipping,
but that is a best-effort wait. QEMU's default retrace bits are emulation
compatibility behavior rather than precise display timing; use a precise
retrace-enabled QEMU configuration or suitable hardware for meaningful vsync
measurements.

Framebuffer channel packing is mask-based. Ten-bit and other wide-channel
formats up to 16 bits per channel use full-range rounded conversion, and
`vbe_is_deep_color()` detects 32 bpp modes with at least 10 bits per color.
The tested QEMU stdvga mode exposes 24 bpp with 8-bit channels and reports
`gfx: color_depth deep=0x00000000 convert=0x00000001`.

The deep-color pipeline itself is closed end-to-end at the memory level.
`vbe_pack_color16`/`vbe_unpack_pixel16` carry 16 bits per channel through
generation and quantize exactly once at the display mode's real channel
width, and `vbe_fill_gradient16` is the production high-precision gradient
renderer. On shallow scanout (8 bits or fewer per channel) the pack path
applies 4x4 Bayer ordered dithering, so spatial averaging recovers precision
the scanout cannot represent per-pixel; deep modes skip dithering
automatically. `tools/test_deepcolor.py` verifies both behaviors bit-exactly
in QEMU: a high-precision ramp through synthetic x2r10g10b10 masks must land
in real framebuffer memory with host-computed exact 10-bit codes, and a
half-quantum constant strip in the real 24 bpp mode must reproduce the exact
ordered-dither pixel mix rather than uniform quantization. What remains
hardware-bound is only the physical deep scanout: no QEMU device exposes
deep-color formats (virtio-gpu's format spec has none at all), so 10-bit
display output requires real hardware with native drivers. Applications and
the canvas ABI still carry 8-bit RGB; the deep pipeline serves
kernel-rendered content and any consumer generating precision beyond 8 bits.

ATA PIO, AHCI and NVMe support 512-byte sector I/O. AHCI selects the first
usable SATA port; NVMe uses namespace 1. The polling drivers have been tested
in QEMU. Physical hardware and multi-controller selection remain unverified.
RTL8139 and Intel E1000 are supported. ACPI discovers a limited S5 shutdown
pattern and I/O reset register, with legacy fallbacks. General AML and MMIO
reset are unsupported.

## Tests

```bat
python tools/test_dhcp.py
python tools/test_dhcp.py --studio
python tools/test_dhcp.py --policy
python tools/test_dhcp.py --store
python tools/test_dhcp.py --private
python tools/test_dhcp.py --update
python tools/test_dhcp.py --studio-debug
python tools/test_dhcp.py --ahci
python tools/test_dhcp.py --nvme
python tools/test_dhcp.py --e1000
python tools/test_dhcp.py --ctor
python tools/test_dhcp.py --debug
python tools/test_package_sign.py
python tools/test_fs_persistence.py
python tools/test_store_update_recovery.py
python tools/test_truetype.py
```

The QEMU tests build disposable images using the normal kernel objects. Set
`QEMU` if the executable is installed elsewhere. When boot-loader latency is
not under test, `GEMINI_PRELOAD_KERNEL=1` preloads the disposable kernel while
still using the test disk image. Most QEMU tests honor
`GEMINI_PRELOAD_KERNEL=1`; `test_truetype.py` preloads by default and uses
`GEMINI_NATIVE_BOOT=1` for the slower native-boot variant. The signing test uses
temporary keys and compiles the BearSSL verifier with the host GCC. Store
tests provision a temporary publisher in a disposable kernel.
