# Gemini SDK 1.3

The SDK provides a header-only C interface to Gemini OS system calls. Include
`<gemini/gemini.h>` for windows, drawing, input, sound, timing, files, process
services, capability discovery and IPv4 networking. Individual headers are
available under `include/gemini/`. The optional `<gemini/canvas.h>` header
adds a caller-allocated software canvas with clipped drawing and bulk window
presentation. The optional `<gemini/truetype.h>` interface in `sdk/truetype.c`
adds scalable TrueType text for trusted fonts. The target is 32-bit x86 Gemini
OS with GCC-compatible inline assembly.

## Build and run

Put the MinGW 32-bit toolchain, NASM and Python on your PATH. Place a C source
file in `posix/` and include the SDK header. The existing `build.bat` builds it
as an ELF and adds it to `/APPS` in the disk image. Run `build.bat`, then
`run.bat`, and launch the app from the desktop or shell.

For a quick compile of the included example from the repository root, run

```bat
python -c "import sys; sys.path.insert(0, 'tools'); import build_posix; build_posix.build_app('posix/sdkdemo.c')"
```

This produces `posix/SDKDEMO.ELF`. Rebuild the image to include it. When an
app references the TrueType entry points, `tools/build_posix.py` automatically
compiles and links `sdk/truetype.c`; manual builds should compile that file and
link the resulting object after the app object. The module uses the process
allocator and floating-point math. The SDK demo
checks the ABI/version capabilities, writes and reads `/APPDATA/SDKDEMO.TXT`,
attempts a TCP socket (accepting an explicit permission denial), draws and
reads back window pixels, and exits after roughly three seconds or on a key
press. It prints `SDKDEMO:passed` or `SDKDEMO:FAIL` to the console and serial
output.

## Example

```c
#include <gemini/gemini.h>

int main(void) {
    if (!gk_has_capability(GK_CAP_GUI_CORE)) return 1;
    gk_win_t win = gk_win_create_content(80, 80, 320, 160, "Hello");
    if (!win) return 1;
    gk_fill_rect(win, 0, 0, 320, 160, 0x20344a);
    gk_draw_string(win, 12, 20, "Hello, Gemini!", 0xffffff);
    for (uint32_t start = gk_ticks(); (uint32_t)(gk_ticks() - start) < 55;) {
        gk_event_t event;
        if (gk_poll_event(win, &event) > 0 && event.type == GK_EVT_KEY) break;
        gk_sleep_ms(50);
    }
    return 0;
}
```

## SDK 1.3 additions

- `sdk/abi/gemini-abi.json` is the machine-readable ABI source of truth. It
  records syscall numbers, public syscall names, event ids, open flags, errno
  values and capability bits. `tools/generate_abi.py` generates
  `include/gemini/abi.h`; use `--check` in regression tests.
- `gk_abi_version()` returns `(major << 16) | minor`. `gk_capabilities(word)`
  returns feature words, and `gk_has_capability(mask)` checks word zero. Use
  these before depending on newer services.
- `gemini/errors.h` provides the typed `gk_error_t` enum plus
  `gk_error_code()`, `gk_error_result()`, `gk_error_name()` and
  `gk_is_error()` helpers. Raw syscalls still return negative errno values.
- `gemini/system.h` wraps process and system services: spawn/wait/execve,
  threads, process listing, signals, terminal local flags, RTC/time, cwd
  helpers and `isatty`. `gemini/appstore.h` exposes the existing package
  installation, repository and busy-status operations.
- `gemini/files.h` now covers the existing kernel file ABI: stat/fstat,
  mkdir/rmdir/unlink/rename, truncate/ftruncate, dup/dup2, pipes, getdents,
  getcwd/chdir and private-directory lookup.
- GUI wrappers now include window titles, minimize/maximize/restore/hide/
  geometry, and bulk pixel readback with `gk_read_pixels`. All kernel
  mouse event types are public: down, up, move and double-click in addition to
  key, click and resize. New content-sized helpers avoid title-bar arithmetic:
  `gk_win_create_content` and `gk_win_set_content_geometry`.
- The kernel implements `SYS_ABI_VERSION` (88) and `SYS_CAPABILITIES` (89).
  The kernel itself consumes the generated ABI constants, so applications and
  the dispatcher cannot drift by editing independent numeric tables.


## Language parity bindings

The SDK 1.3 GUI surface is available beyond C/C++:

- Rust: `posix/rust/gemini/` exposes `gemini::gui::Window`, events, blit and
  pixel readback. ABI constants are generated into `abi_generated.rs`.
- WebAssembly: `posix/wasm.c` implements the language-neutral `gemini` host
  import namespace. `posix/wasmgo/gemini/` is the TinyGo binding package and
  `gogfx` is the shared demo.
- Nim: `posix/nim/gemini.nim` and generated `gemini_abi.nim` wrap the small C
  runtime shim in `gemini_nim_runtime.c`.
- Embedded Swift: `posix/swift/Gemini.swift` wraps the C shim in
  `posix/swift/runtime.c`.
- Lua: `LUA.ELF` installs a global `gemini` table with window, drawing,
  blit/readback, title/state, timing and speaker functions.
- PHP: `PHP.ELF` includes the native `gemini` extension with the same small
  function surface.

`posix/rust/rustgfx.rs`, `posix/nim/nimgfx.nim`,
`posix/swift/swiftgfx.swift`, `posix/wasmgo/gogfx/main.go`,
`posix/luagfx.lua` and `posix/phpgfx.php` implement the same window/drawing/
blit/readback smoke test. `python tools/test_language_parity.py` boots them
together in a disposable QEMU image and checks their serial markers.
Each binding also provides a caller-buffer canvas with clipped RGB drawing:
pixels, rectangles, lines, circles/ellipses, polygons, opaque and alpha sprite
blits (including nearest-neighbor scaling), ARGB blending, bitmap-font text,
and partial or staged atomic presentation. Rust, Nim and Embedded Swift link
the shared allocation-free C canvas bridge; TinyGo/WASM dispatches to that
bridge through a checked wasm3 import. Lua and PHP provide equivalent runtime
helpers and load their generated default font payloads from `/APPS`. Rust
borrows a mutable slice, TinyGo and Nim retain the caller's slice/sequence,
Swift borrows an `UnsafeMutableBufferPointer` that must outlive the canvas,
Lua retains a table, and PHP stores an array using copy-on-write semantics.
The shared subset caps canvases at 4,194,304 pixels (16 MiB of RGB data),
matching the kernel's `GK_GUI_MAX_BLIT_PIXELS` single-transfer limit. Width
and height each remain 16-bit ABI fields. The C reference can describe larger
backing stores for custom chunked presentation, but no single tightly packed
bulk transfer may exceed that limit. This is an upper bound rather than an
allocation guarantee: runtime overhead and the 32 MiB user heap can lower the
largest canvas a particular language or program can hold. Text APIs decode
UTF-8 and include a compact 8x8 Latin-1 bitmap; common decomposed Latin
accents are composed while drawing. Malformed UTF-8 and code points outside Latin-1 use
the `?` glyph. Custom bitmap fonts address code points 0..255. Atomic
presentation stages partial/padded regions for one bulk blit, not a vsync or
page-flip guarantee. The C SDK remains the complete reference API.
Constructors are `gui::Canvas::new` (Rust), `gemini.NewCanvas` (TinyGo),
`newCanvas` (Nim), `GeminiCanvas` (Swift), `gemini.newCanvas` (Lua), and
`GeminiCanvas::fromPixels` (PHP). Run
`python tools/test_canvas_language_parity.py` to build the native/wasm demos
and the current WASM.ELF host driver in temporary directories, then verify
primitive, blend, sprite, text, and partial-present readbacks for all six
languages in QEMU without replacing the tracked app artifacts.
`python tools/generate_language_canvas_font.py --check` verifies the Lua/PHP
default-font payloads.

## API notes

- Window handles are opaque. For historical compatibility,
  `gk_win_create(x, y, width, height, title)` and `gk_win_set_geometry` use
  OUTER window dimensions. The drawable content surface is smaller by two
  border pixels horizontally and by `GK_WIN_TITLE_BAR_HEIGHT + 2` pixels
  vertically. Prefer `gk_win_create_content` and
  `gk_win_set_content_geometry`, whose width/height describe the drawable
  surface directly. Drawing coordinates, resize events and mouse events are
  content-relative. `gk_blit` accepts tightly packed 32-bit ARGB pixels.
  Windows are cleaned up when their owning process exits.
- `gk_poll_event` returns 1 for an event, 0 when none is pending, or a negative
  error. `gk_beep(0)` stops a tone.
- `gk_canvas_t` is a caller-owned 32-bit RGB pixel buffer using the existing
  `0x00RRGGBB` color convention; initialize it with
  `gk_canvas_init()` and provide at least `(height - 1) * stride + width`
  pixels. Drawing clips to the canvas. A tightly packed full-canvas present
  uses one `gk_blit` syscall; presenting a partial or padded-stride region
  uploads one row per syscall unless the caller uses the staged atomic
  presentation helpers below. No memory is allocated by the canvas API.
  Circle and ellipse helpers use integer scan conversion and accept radii up
  to 65535 pixels, matching the canvas dimension limit. Polygon outlines are
  closed; filled polygons use caller-provided intersection scratch storage
  sized to the vertex count. `gk_canvas_blit()` and `gk_canvas_blit_rect()`
  copy strided caller-owned pixel images with source and destination clipping;
  `gk_canvas_blit_scaled()` and `gk_canvas_blend_blit_scaled()` add clipped
  nearest-neighbor scaling for opaque RGB and ARGB sprites. Source storage
  must not overlap the canvas buffer.
  `gk_canvas_blend_pixel/rect/blit` helpers take `0xAARRGGBB` source pixels
  and produce opaque `0x00RRGGBB` pixels with rounded integer compositing.
  `gk_canvas_draw_text()` accepts caller-owned 8-bit coverage or packed
  1-bit `gk_bitmap_font_t` data for byte-oriented text. The UTF-8-aware
  `gk_canvas_draw_text_utf8()` accepts an explicit byte length and an optional
  custom font; `gk_canvas_draw_text_default()` is its null-terminated bundled
  font wrapper. The 8x8 font covers ASCII and Latin-1, supports common
  precomposed/decomposed accents, and uses `?` for malformed UTF-8 or
  unsupported Unicode. Newline and tab handling are included. Its ASCII
  glyphs are generated from the kernel font; run
  `python tools/generate_canvas_font.py --check` to verify freshness.
  `<gemini/truetype.h>` is an optional scalable-text layer rather than part
  of the allocation-free canvas core. `gk_ttf_init()` is the fast trusted-font
  path; caller-owned font bytes must remain alive and unmodified while the
  font handle is used. For downloaded or user-supplied fonts, use
  `gk_ttf_validate()` plus `gk_ttf_init_checked()` or the checked index variant.
  Validation bounds the table directory, required tables, supported Unicode
  cmap formats, `loca`/`glyf` outlines, compound-glyph references and compound
  recursion depth. Checked initialization also disables stb_truetype's
  unvalidated `kern`/GPOS/SVG readers. This reduces malformed-font risk, but
  it is still a defensive parser subset rather than a formal memory-safety
  proof; CFF/OpenType outlines, variable fonts and color fonts are outside the
  checked subset.
  Small rasterized glyphs are retained in a process-global least-recently-used
  cache limited to 64 bitmaps of at most 4096 coverage bytes each (256 KiB of
  coverage data, plus allocator overhead). Cache keys include the font
  initialization, glyph, exact pixel height and horizontal subpixel shift.
  Oversized glyphs allocate temporary bitmaps instead of using the cache. Up
  to four shaped text layouts of at most 1024 input bytes are also retained.
  `gk_ttf_cache_clear()` releases both caches; clearing is optional because
  they are bounded. Cache access is internally synchronized, but the rest of
  the freestanding C runtime is not a general thread-safe allocator contract.
  Pixel heights are positive values up to 512. Text is explicit-length UTF-8
  mapped through Unicode cmaps and alpha-blended over the canvas. Newline,
  carriage-return and tab handling match the bitmap text API, and common
  decomposed Latin accents are composed. The bounded layout engine applies
  Latin ligature substitution (including OpenType GSUB ligatures where
  present), limited Arabic joining-form substitution, and simplified RTL
  reordering. `gk_ttf_measure_text_chain_utf8()` and
  `gk_canvas_draw_ttf_text_chain_utf8()` use an application-supplied ordered
  font chain, selecting the first font with a cmap glyph for each codepoint;
  metrics and line breaking use the first font. Missing glyphs try U+FFFD,
  then `?`, then `.notdef`. Zero-width combining marks are horizontally
  centered over the preceding base glyph as a fallback.
  `gk_ttf_measure_text_utf8()` returns the maximum horizontal advance, not a
  tight ink bounding box. This is not a full HarfBuzz/Unicode implementation:
  complex scripts other than basic Arabic, complete bidirectional control
  processing, GPOS/anchor mark positioning, vertical mark stacking, color
  emoji and hinting-aware output remain unsupported.
  SECURITY: the underlying parser is stb_truetype v1.26. Upstream explicitly
  states that it does not range-check every offset. Never use the fast
  trusted-font APIs on untrusted downloaded or user-supplied font data, and
  treat checked loading as risk reduction rather than a complete guarantee.
  LANGUAGE BINDINGS: the scalable renderer is available in every Milestone 2
  language, always through the same sdk/truetype.c implementation:
  - Rust: gemini::gui::TtfChain (validate/init/line_height/measure) plus
    Canvas::draw_ttf_text; the chain borrows the font byte slices, keeping
    lifetimes honest at compile time.
  - TinyGo: gemini.TtfValidate/TtfInitChain plus Canvas.DrawTtfText. WASM
    guests cannot link C, so the wasm3 host driver forwards TTF operations
    through the gemini_canvas_dispatch bridge (ops 22..28). Init copies font
    bytes into host memory, so guest heap movement cannot dangle the parsed
    font; copies are intentionally never freed per process.
  - Nim: validateTtf/initTtfChain/ttfLineHeight/measureTtfText/
    drawTtfText/ttfCacheClear in posix/nim/gemini.nim; the chain object
    retains the font byte seqs.
  - Embedded Swift: GeminiTtf in posix/swift/Gemini.swift plus
    GeminiCanvas.drawTtfText. Handle storage is caller-owned (48 machine
    words per font). posix/swift/runtime.c supplies the freestanding
    malloc/calloc/free/floor/ceil/sqrt/fmod/pow/cos/acos the renderer needs
    and posix/swift/clangshim supplies the libc headers; the floor/fmod/pow
    implementations are renderer-grade, not correctly-rounded libm.
  - Lua: gemini.ttfInit/ttfFree/ttfLineHeight/ttfMeasure/ttfDraw/
    ttfCacheClear plus GeminiCanvas:drawTtfText in posix/gemcanvas.lua.
    Handles are slot numbers; font bytes are copied into host memory at init
    and released by ttfFree. Rendering round-trips the pixel table through
    the engine per call, so prefer fewer longer strings.
  - PHP: gemini_ttf_init/free/line_height/measure/draw/cache_clear in the
    gemini extension plus GeminiCanvas::drawTtfText in posix/gemcanvas.php.
    Same handle and copy semantics as Lua; arrays are values, so the wrapper
    reassigns the pixel array from the native result.
  All bindings use checked font initialization by default. The six-language
  parity harness boots TrueType sections in QEMU; see
  tools/test_canvas_language_parity.py.
  `gk_canvas_present_atomic()` and `gk_canvas_present_rect_atomic()` stage
  padded or partial regions in non-overlapping caller scratch memory and issue
  one bulk blit. This is a single-call frame submission, not a vsync or
  hardware page-flip guarantee for the application, and needs no new kernel
  syscall. The desktop compositor may independently use Bochs VBE page
  flipping when that hardware interface is present.
- `SYS_PROCESS_SLEEP` consumes native kernel ticks. Use `gk_sleep_ms(ms)` or
  the `gk_sleep(ms)` alias for millisecond sleeps; use `gk_sleep_ticks()` only
  when raw tick control is intentional. Timing uses the kernel's approximately
  18 Hz timer.
- File functions return negative error codes directly. Reads and writes return
  byte counts and may be short. Shared `/APPDATA` and the app's private directory
  are writable. `gk_private_dir` writes a path of the form
  `/APPPRIVATE/<32 uppercase hex digits>` with no trailing slash; append `/`
  yourself before a file name. Close descriptors with `gk_close`.
- `gk_ipv4(0x7f000001, 80)` constructs an address for 127.0.0.1:80. TCP
  `gk_connect` and `gk_recv` can return `-GK_EAGAIN`. Sleep and retry with a
  timeout. `gk_recv` returns 0 at EOF. Handle short sends. DNS resolution also
  requires retries and uses a shared kernel resolver, so concurrent lookups
  can interfere. Networking needs a configured network interface. Capability
  bits report kernel feature support, not per-process permission: untrusted
  applications can still receive `-GK_ERR_PERM` from socket operations until
  the user or launcher grants network access. Datagram send/receive, server
  sockets and TLS are exposed in `gemini/sockets.h`. See `gemini/cpp.h` for
  C++ descriptor wrappers.
- `gemini/debug.h` provides `GK_BREAK` and `GK_DEBUG_POINT` for explicit source
  checkpoints and integer values. See [PLATFORM_GUIDE.md](../PLATFORM_GUIDE.md).
- `GEMINI_SDK_VERSION_MAJOR` and `GEMINI_SDK_VERSION_MINOR` identify this API
  release. Existing `posix/gemkit.h` includes the shared graphics header for
  compatibility with existing ports. The Rust `gemini` crate in
  `posix/rust/gemini/` supplies separate Rust file and network wrappers.

## Host conformance testing

`GEMKIT_HOST` now routes SDK calls into `sdk/hostmock.c` instead of no-op
stubs. The mock records every syscall and implements the documented argument
packing, window backing stores, event queues, an in-memory file system, pipes,
basic socket state, time, capability and version queries. Because the target
ABI is 32-bit, the host mock registers 64-bit host pointers and exchanges
small synthetic tokens through the 32-bit syscall arguments.

Run the host regression suite from the repository root:

```bat
python tools/test_sdk_conformance.py
```

The script checks that generated `abi.h` is current, builds the mock and
conformance test with warnings as errors, runs it, and compiles
`posix/sdkdemo.c` as a freestanding i386 object. This is the fast pre-QEMU
regression test. It also verifies that a 40x10 canvas uses one bulk-blit
syscall rather than 400 per-pixel drawing syscalls. QEMU remains the final
integration test.

## QEMU regression test

After building the example, run `python tools/test_elf_permissions.py --sdk`.
The test builds a disposable QEMU image and checks the SDK demo's serial marker
alongside ELF protection and continued execution. Set the `QEMU` environment
variable if QEMU is installed outside the default Windows location.
`posix/canvasdemo.c` is the standalone interactive canvas example; the
rendering benchmark test also boots it and checks its pixel-readback marker.
`python tools/test_truetype.py` boots `tools/ttfdemo.c` with vendored
Verdana and Arial test fonts in a disposable image. It checks checked font
loading and malformed-font rejection, scalable rendering,
precomposed/decomposed Unicode equivalence, zero-width combining-mark
placement, Latin ligatures, limited Arabic shaping, ordered font-chain
fallback, canvas readback markers and the glyph-cache cold/warm cycle
benchmark. The test preloads the kernel by default
because boot latency is not under test;
set `GEMINI_NATIVE_BOOT=1` to exercise the slower BIOS disk-loading path.

## Rendering benchmark

Run `python tools/test_render_benchmark.py` to build temporary rendering apps,
compile the current GUI and compositor sources, and boot them with the canvas
demo in a disposable QEMU image. It compares 16 identical 64x48 frames drawn
with per-pixel syscalls versus bulk blits, and 16 padded 16x12 updates sent
row-by-row versus staged into one blit. Results include syscall counts, timer
ticks, and raw TSC cycles per frame. The same boot enables temporary
compositor counters and reports an end-to-end mixed demo+benchmark workload:
composed frames, frame-clock ticks, approximate fps, cycles per composed frame,
damage regions per frame, video-memory copy pixels per frame, and exact
presentation bytes copied. The
interactive canvas demo intentionally runs concurrently, so this is a
realistic multi-window workload rather than an isolated microbenchmark. TSC
values are useful within
one run; do not compare raw cycle values across different hosts or QEMU
settings. The test also requires the `ATA:fast`, BGA page-flip readiness,
first-flip, 8-bit-channel depth and wide-channel conversion markers in the
QEMU serial log. In the tested QEMU stdvga configuration the depth marker
reports `deep=0 convert=1`: the
kernel can pack and unpack framebuffer channels wider than 8 bits when a
mode advertises them, but stdvga exposes 8-bit channels and the application
canvas format remains 8-bit RGB, so end-to-end 10-bit output is not available
on that backend.
