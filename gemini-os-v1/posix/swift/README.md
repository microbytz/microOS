# Embedded Swift on Gemini

The build produces native i386 Gemini ELF programs from Embedded Swift.
Run `run SWIFTTEST.ELF` in Gemini after rebuilding the OS.

Add a `.swift` file here with a C entry point

```swift
@_cdecl("gemini_swift_main")
public func swiftMain() -> Int32 {
    Gemini.write("Hello from Swift\n")
    return 0
}
```

The build links each source with `Gemini.swift`, the C runtime shim and
the Gemini linker script. The SDK currently provides console output for
static strings and nonnegative integers. The shim supports allocation
and reuse in a single task. Foundation and the full Swift runtime are
outside this Embedded Swift build.

Run `python tools/build_swift.py` from the project root. The local
experiment uses the Windows 2026-12-10 Swift development snapshot and
the matching Linux snapshot's `usr/lib/swift/embedded` and `shims`
modules. The compiler and modules must come from compatible builds.
Set `SWIFTC` to the Windows `swiftc.exe` path and
`SWIFT_EMBEDDED_ROOT` to the directory containing `embedded` and
`shims` to use another installation. The toolchain must also provide
`clang.exe` and `lld.exe` beside `swiftc.exe`.

The build sets `MIMALLOC_DISABLE_REDIRECT=1` for compiler subprocesses
on Windows. If the toolchain is absent, the optional build step skips
Swift and prints a message.

After an OS build, run `python tools/test_nim_boot.py --swift` to
test the executable in a disposable QEMU image.
