#!/usr/bin/env python3
"""Build POSIX apps for Gemini OS: real ELF32 binaries via MinGW + objcopy.

Pipeline per app:
  gcc -m32 -ffreestanding -nostdlib -I libc -c app.c
  nasm -f win32 libc/crt0.asm
  ld -m i386pe -Ttext 0x08040000 -e _start objs -> PE exe
  objcopy -O elf32-i386 PE -> real ELF32  (posix/<NAME>.ELF)

The kernel's elf.c loader maps the PT_LOAD segment(s) and runs them ring-3.
"""
import glob, io, os, re, struct, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
POSIX_DIR = os.path.join(ROOT, 'posix')
LIBC = os.path.join(ROOT, 'libc')
BUILD = os.path.join(ROOT, 'posix_build')
TEXT_BASE = 0x08040000   # inside the user image region, above .GEXE base

CFLAGS = ['-m32', '-ffreestanding', '-nostdlib', '-fno-builtin',
          '-fno-stack-protector', '-fno-stack-check',
          '-mno-stack-arg-probe', '-Os', '-I' + LIBC]
LIBCXX = os.path.join(ROOT, 'libcxx')
# C++ apps: exceptions ON (async unwind tables give every function an FDE),
# no RTTI flag — catch matching needs typeinfo objects anyway.
CXXFLAGS = CFLAGS + ['-fexceptions', '-fasynchronous-unwind-tables',
                     '-fno-use-cxa-atexit', '-nostdinc++', '-I', LIBCXX]
LDSCRIPT = os.path.join(ROOT, 'tools', 'posix.ld')
CPP_SUPPORT = os.path.join(LIBC, 'cpp_support.cpp')
EH_CPP = os.path.join(LIBC, 'eh.cpp')
EH_ASM = os.path.join(LIBC, 'eh_support.asm')
EH_BEGIN = os.path.join(LIBC, 'ehbegin.asm')
EH_END = os.path.join(LIBC, 'ehend.asm')


def run(cmd, env=None):
    print('+', ' '.join(cmd))
    if subprocess.call(cmd, env=env) != 0:
        sys.exit('command failed')


SCRIPT_MT = os.path.getmtime(os.path.abspath(__file__))


def stale(out, inputs):
    """True if out is missing or older than any input (or this script — flag
    and recipe changes must rebuild everything downstream)."""
    try:
        ot = os.path.getmtime(out)
    except OSError:
        return True
    if ot < SCRIPT_MT:
        return True
    for i in inputs:
        try:
            if os.path.getmtime(i) > ot:
                return True
        except OSError:
            return True
    return False


def archive(out, objs):
    """ar rcs only when some member object is newer than the archive �
    an unconditional re-archive would cascade a relink of every app that
    links it (the archive mtime is a build_app input)."""
    if not objs or stale(out, objs):
        run(['ar', 'rcs', out] + objs)



def build_app(src, extra_cflags=None, extra_objs=None):
    name = os.path.splitext(os.path.basename(src))[0]
    objs = []
    crt0_o = os.path.join(BUILD, 'crt0.o')
    if stale(crt0_o, [os.path.join(LIBC, 'crt0.asm')]):
        run(['nasm', '-f', 'win32', os.path.join(LIBC, 'crt0.asm'), '-o', crt0_o])
    setjmp_o = os.path.join(BUILD, 'setjmp.o')
    if stale(setjmp_o, [os.path.join(LIBC, 'setjmp.asm')]):
        run(['nasm', '-f', 'win32', os.path.join(LIBC, 'setjmp.asm'), '-o', setjmp_o])
    libc_o = os.path.join(BUILD, 'libc.o')
    if stale(libc_o, [os.path.join(LIBC, 'libc.c')]):
        run(['gcc'] + CFLAGS + ['-c', os.path.join(LIBC, 'libc.c'), '-o', libc_o])
    objs = [crt0_o, libc_o, setjmp_o]
    app_o = os.path.join(BUILD, name + '.o')
    is_cpp = src.endswith('.cpp')
    cc = 'g++' if is_cpp else 'gcc'
    flags = (CXXFLAGS if is_cpp else CFLAGS) + (extra_cflags or [])
    # Skip straight to the existing ELF when nothing it depends on changed.
    # This script itself is an input so flag/layout edits rebuild everything.
    elf = os.path.join(POSIX_DIR, name.upper() + '.ELF')
    inputs = [src, LDSCRIPT, os.path.join(LIBC, 'libc.c'),
              os.path.join(LIBC, 'crt0.asm'), os.path.join(LIBC, 'setjmp.asm')
              ] + list(extra_objs or [])
    # Local #include "x.h" headers resolve relative to the source file's
    # directory; treat the ones that exist as inputs so header edits (e.g.
    # posix/gemkit.h) rebuild dependent apps.
    try:
        src_text = io.open(src, encoding='utf-8', errors='replace').read()
        for m in re.finditer(r'#include "([^"]+)"', src_text):
            hdr = os.path.join(os.path.dirname(os.path.abspath(src)), m.group(1))
            if os.path.isfile(hdr):
                inputs.append(hdr)
    except OSError:
        pass
    if is_cpp:
        inputs += [CPP_SUPPORT, EH_CPP, EH_ASM, EH_BEGIN, EH_END]
    if not stale(elf, inputs):
        return elf
    run([cc] + flags + ['-c', src, '-o', app_o])
    objs.append(app_o)
    if is_cpp:
        # ehbegin brackets .eh_frame from the front, ehend from the back
        ehb_o = os.path.join(BUILD, 'ehbegin.o')
        if stale(ehb_o, [EH_BEGIN]):
            run(['nasm', '-f', 'win32', EH_BEGIN, '-o', ehb_o])
        objs.insert(0, ehb_o)
        cpp_o = os.path.join(BUILD, 'cpp_support.o')
        if stale(cpp_o, [CPP_SUPPORT]):
            run(['g++'] + CXXFLAGS + ['-c', CPP_SUPPORT, '-o', cpp_o])
        objs.append(cpp_o)
        eh_o = os.path.join(BUILD, 'eh.o')
        if stale(eh_o, [EH_CPP]):
            run(['g++'] + CXXFLAGS + ['-c', EH_CPP, '-o', eh_o])
        objs.append(eh_o)
        ehs_o = os.path.join(BUILD, 'eh_support.o')
        if stale(ehs_o, [EH_ASM]):
            run(['nasm', '-f', 'win32', EH_ASM, '-o', ehs_o])
        objs.append(ehs_o)
        ehe_o = os.path.join(BUILD, 'ehend.o')
        if stale(ehe_o, [EH_END]):
            run(['nasm', '-f', 'win32', EH_END, '-o', ehe_o])
    objs += (extra_objs or [])
    # ehend.o must be last: its .eh_frame input marks eh_frame_end, and
    # archives' FDEs land wherever their inputs do in link order.
    if is_cpp:
        objs.append(ehe_o)
    pe = os.path.join(BUILD, name + '.tmp.exe')
    run(['ld', '-m', 'i386pe', '--image-base', '0', '-T', LDSCRIPT] +
        objs + ['-o', pe])
    elf = os.path.join(POSIX_DIR, name.upper() + '.ELF')
    run(['objcopy', '-O', 'elf32-i386', pe, elf])
    # sanity: read back the ELF header
    d = open(elf, 'rb').read()
    assert d[:4] == b'\x7fELF', 'objcopy did not produce ELF'
    (etype, machine, entry, phoff) = struct.unpack_from('<HHIxxII', d, 16) \
        if False else (struct.unpack_from('<H', d, 16)[0],
                       struct.unpack_from('<H', d, 18)[0],
                       struct.unpack_from('<I', d, 24)[0],
                       struct.unpack_from('<I', d, 28)[0])
    assert machine == 3, 'not i386 ELF'
    print(f'[posix] {name}: entry=0x{entry:08x} -> {os.path.basename(elf)}')
    return elf


def build_gemini_rlib():
    """The `gemini` support crate — no_std rlib linked into every Rust app.
    Provides println!/fs/net/process plus the freestanding glue (global
    allocator, panic handler, unwind/probestack stubs)."""
    src = os.path.join(POSIX_DIR, 'rust', 'gemini', 'lib.rs')
    out = os.path.join(BUILD, 'libgemini.rlib')
    if not os.path.exists(out) or \
       os.path.getmtime(src) > os.path.getmtime(out):
        run(['rustc', '--crate-name', 'gemini', '--crate-type', 'rlib',
             '--target', 'i686-pc-windows-gnu', '--edition', '2021',
             '-C', 'panic=abort', '-C', 'relocation-model=static', '-O',
             src, '-o', out])
    return out


def build_rust_app(src, gemini_rlib):
    """Rust #![no_std] app: rustc --crate-type staticlib (i686-pc-windows-gnu
    emits COFF objects that mix with our MinGW objects), linked like any
    other posix app. The .rs must export `#[no_mangle] pub extern "C" fn
    main`; all freestanding shims come from the gemini rlib."""
    name = os.path.splitext(os.path.basename(src))[0]
    ar_out = os.path.join(BUILD, 'lib' + name + '.a')
    if not os.path.exists(ar_out) or \
       os.path.getmtime(src) > os.path.getmtime(ar_out):
        run(['rustc', '--crate-type', 'staticlib',
             '--target', 'i686-pc-windows-gnu', '--edition', '2021',
             '-C', 'panic=abort', '-C', 'relocation-model=static', '-O',
             '--extern', 'gemini=' + gemini_rlib,
             src, '-o', ar_out])
    crt0_o = os.path.join(BUILD, 'crt0.o')
    run(['nasm', '-f', 'win32', os.path.join(LIBC, 'crt0.asm'), '-o', crt0_o])
    setjmp_o = os.path.join(BUILD, 'setjmp.o')
    run(['nasm', '-f', 'win32', os.path.join(LIBC, 'setjmp.asm'), '-o', setjmp_o])
    libc_o = os.path.join(BUILD, 'libc.o')
    run(['gcc'] + CFLAGS + ['-c', os.path.join(LIBC, 'libc.c'), '-o', libc_o])
    pe = os.path.join(BUILD, name + '.tmp.exe')
    run(['ld', '-m', 'i386pe', '--image-base', '0', '-T', LDSCRIPT,
         crt0_o, libc_o, setjmp_o, ar_out, '-o', pe])
    elf = os.path.join(POSIX_DIR, name.upper() + '.ELF')
    run(['objcopy', '-O', 'elf32-i386', pe, elf])
    d = open(elf, 'rb').read()
    assert d[:4] == b'\x7fELF', 'objcopy did not produce ELF'
    print(f'[rust] {name}: {len(d)} bytes -> {os.path.basename(elf)}')


def find_kotlinc_js():
    """kotlinc-js launcher: $KOTLINC/bin, <workspace>/kotlinc/bin, or PATH.
    Returns the executable path plus its home (for -libraries klibs)."""
    candidates = []
    env = os.environ.get('KOTLINC_HOME') or os.environ.get('KOTLIN_HOME')
    if env:
        candidates.append(os.path.join(env, 'bin'))
    candidates.append(os.path.join(os.path.dirname(ROOT), 'kotlinc', 'bin'))
    for b in candidates:
        for exe in ('kotlinc-js.bat', 'kotlinc-js.cmd', 'kotlinc-js'):
            p = os.path.join(b, exe)
            if os.path.exists(p):
                return p, os.path.dirname(b)
    return 'kotlinc-js', ''   # fall back to PATH


def build_kotlin_app(src):
    """Kotlin/JS app: kotlinc-js IR backend -> single-file plain script,
    injected into /APPS as <NAME>.JS and run by QJS.ELF. The stdlib klib is
    pulled from the compiler's own lib dir. ir-output-dir is *cleaned* by the
    compiler — always a dedicated dir, never the source dir."""
    name = os.path.splitext(os.path.basename(src))[0]
    out_js = os.path.join(POSIX_DIR, name.upper() + '.JS')
    if os.path.exists(out_js) and \
       os.path.getmtime(src) <= os.path.getmtime(out_js):
        return out_js
    kotlinc, home = find_kotlinc_js()
    klib = os.path.join(home, 'lib', 'kotlin-stdlib-js.klib')
    if not os.path.exists(klib):
        raise RuntimeError('kotlin-stdlib-js.klib not found under ' + home)
    out_dir = os.path.join(BUILD, 'kt_' + name)
    os.makedirs(out_dir, exist_ok=True)
    run([kotlinc, '-Xir-produce-js',
         '-ir-output-dir', out_dir, '-ir-output-name', name,
         '-module-kind', 'plain', '-target', 'es5',
         '-libraries', klib, src])
    produced = os.path.join(out_dir, name + '.js')
    if not os.path.exists(produced):
        raise RuntimeError('kotlinc-js produced no ' + produced)
    with open(produced, 'rb') as f:
        data = f.read()
    with open(out_js, 'wb') as f:
        f.write(data)
    print(f'[kotlin] {name}: {len(data)} bytes -> {os.path.basename(out_js)}')
    return out_js


def find_tinygo():
    """tinygo launcher + PATH prefix for go.exe and wasm-opt.
    Looks in <workspace>/tinygo/bin, <workspace>/go/bin and
    <workspace>/binaryen/bin, then falls back to PATH."""
    ws = os.path.dirname(ROOT)
    tg = os.path.join(ws, 'tinygo', 'bin', 'tinygo.exe')
    path_extra = []
    for rel in ('go/bin', 'binaryen/bin'):
        p = os.path.join(ws, rel)
        if os.path.isdir(p):
            path_extra.append(p)
    if not os.path.exists(tg):
        tg = 'tinygo'
    return tg, path_extra


def build_go_app(src):
    """TinyGo -> WASI wasm module, injected into /APPS as <NAME>.WASM and
    run by WASM.ELF (wasm3 + our WASI-lite shim)."""
    name = os.path.splitext(os.path.basename(src))[0]
    out_wasm = os.path.join(POSIX_DIR, name.upper() + '.WASM')
    if os.path.exists(out_wasm) and \
       os.path.getmtime(src) <= os.path.getmtime(out_wasm):
        return out_wasm
    tinygo, path_extra = find_tinygo()
    tmp = os.path.join(BUILD, name + '.tmp.wasm')
    env = dict(os.environ)
    if path_extra:
        # Windows env is case-insensitive — keep the existing PATH key's case
        # so we don't end up with duplicate PATH/Path entries the child misses.
        pkey = next((k for k in env if k.lower() == 'path'), 'PATH')
        env[pkey] = os.pathsep.join(path_extra + [env.get(pkey, '')])
    run([tinygo, 'build', '-target=wasi', '-o', tmp, src], env=env)
    if not os.path.exists(tmp):
        raise RuntimeError('tinygo produced no ' + tmp)
    with open(tmp, 'rb') as f:
        data = f.read()
    with open(out_wasm, 'wb') as f:
        f.write(data)
    print(f'[tinygo] {name}: {len(data)} bytes -> {os.path.basename(out_wasm)}')
    return out_wasm
    return elf


def build_mpy():
    """Build the Gemini MicroPython port from vendored sources.

    Unlike the rest of posix/, MPY is a multi-object runtime with generated
    qstr/module headers, so its port owns a Makefile under vendor/micropython.
    The link step reuses posix_build/crt0.o, libc.o, and setjmp.o, which the
    normal app loop above has already produced.
    """
    port = os.path.join(ROOT, 'vendor', 'micropython-1.24.1', 'ports', 'gemini')
    if os.path.isdir(port):
        run(['make', '-C', port, '-j2'])


def main():
    os.makedirs(BUILD, exist_ok=True)
    # Vendored Taskwarrior libshared — all 25 .cpp -> static archive, so any
    # app can link the pieces it needs (-U_WIN32 forces the POSIX branches).
    lshared = os.path.join(ROOT, 'vendor', 'libshared', 'src')
    ls_flags = CXXFLAGS + ['-U_WIN32', '-UWIN32', '-U__WIN32', '-U__WIN32__',
                           '-I', lshared]
    ls_objs = []
    if os.path.isdir(lshared):
        for src in sorted(glob.glob(os.path.join(lshared, '*.cpp'))):
            lo = os.path.join(
                BUILD, 'lshared_' +
                os.path.splitext(os.path.basename(src))[0] + '.o')
            if not os.path.exists(lo) or \
               os.path.getmtime(src) > os.path.getmtime(lo):
                run(['g++'] + ls_flags + ['-c', src, '-o', lo])
            ls_objs.append(lo)
        archive(os.path.join(BUILD, 'libshared.a'), ls_objs)

    # Taskwarrior v2.6.2 — all of src/ + commands/ + columns/ into an archive.
    # include order matters: taskwarrior dirs must precede libshared so its
    # own Lexer.h/Table.h etc. win over libshared's same-named headers.
    task = os.path.join(ROOT, 'vendor', 'taskwarrior')
    if os.path.isdir(task):
        task_inc = ['-I', os.path.join(task, 'src'),
                    '-I', os.path.join(task, 'src', 'commands'),
                    '-I', os.path.join(task, 'src', 'columns'),
                    '-I', os.path.join(task, 'src', 'libshared', 'src'),
                    '-I', lshared]
        task_flags = (CXXFLAGS + ['-U_WIN32', '-UWIN32', '-U__WIN32',
                                  '-U__WIN32__'] + task_inc)
        t_objs = []
        for d in ('src', os.path.join('src', 'commands'),
                  os.path.join('src', 'columns')):
            for src in sorted(glob.glob(os.path.join(task, d, '*.cpp'))):
                # calc.cpp/lex.cpp are standalone utilities with their own
                # main() — they must not join the task archive.
                if os.path.basename(src) in ('calc.cpp', 'lex.cpp'):
                    continue
                lo = os.path.join(
                    BUILD, 'task_' + os.path.basename(d) + '_' +
                    os.path.splitext(os.path.basename(src))[0] + '.o')
                if not os.path.exists(lo) or \
                   os.path.getmtime(src) > os.path.getmtime(lo):
                    run(['g++'] + task_flags + ['-c', src, '-o', lo])
                t_objs.append(lo)
        archive(os.path.join(BUILD, 'task.a'), t_objs)

    # Vendored Lua 5.4.8 — all of src/ except the standalone interpreter
    # (lua.c) and compiler (luac.c) into a static archive; posix/lua.c is
    # our own driver and links lua.a.
    lua_src = os.path.join(ROOT, 'vendor', 'lua-5.4.8', 'src')
    lua_objs = []
    if os.path.isdir(lua_src):
        lua_flags = CFLAGS + ['-U_WIN32', '-UWIN32', '-U__WIN32', '-U__WIN32__',
                              '-DLUA_USE_C89', '-I', lua_src]
        for src in sorted(glob.glob(os.path.join(lua_src, '*.c'))):
            if os.path.basename(src) in ('lua.c', 'luac.c'):
                continue
            lo = os.path.join(
                BUILD, 'lua_' + os.path.splitext(os.path.basename(src))[0] + '.o')
            if not os.path.exists(lo) or \
               os.path.getmtime(src) > os.path.getmtime(lo):
                run(['gcc'] + lua_flags + ['-c', src, '-o', lo])
            lua_objs.append(lo)
        archive(os.path.join(BUILD, 'lua.a'), lua_objs)

    # Vendored QuickJS 2024-01-13 — the five core sources into qjs.a;
    # posix/qjs.c is our own driver. -DEMSCRIPTEN selects the no-threads,
    # no-malloc_usable_size code paths.
    qjs_src = os.path.join(ROOT, 'vendor', 'quickjs-2024-01-13')
    qjs_objs = []
    if os.path.isdir(qjs_src):
        qjs_flags = CFLAGS + ['-U_WIN32', '-UWIN32', '-U__WIN32', '-U__WIN32__',
                              '-DEMSCRIPTEN', '-DCONFIG_VERSION="\\"2024-01-13\\""',
                              '-include', os.path.join(POSIX_DIR, 'qjs_pre.h'),
                              '-I', qjs_src]
        for name in ('quickjs', 'cutils', 'libregexp', 'libunicode', 'libbf'):
            src = os.path.join(qjs_src, name + '.c')
            lo = os.path.join(BUILD, 'qjs_' + name + '.o')
            if not os.path.exists(lo) or \
               os.path.getmtime(src) > os.path.getmtime(lo):
                run(['gcc'] + qjs_flags + ['-c', src, '-o', lo])
            qjs_objs.append(lo)
        archive(os.path.join(BUILD, 'qjs.a'), qjs_objs)

    # Vendored SQLite 3.49.2 amalgamation — one big TU into sqlite3.o; the
    # posix/sql.c driver links it directly. SQLITE_OS_OTHER selects our own
    # VFS (defined in sql.c); single-process => THREADSAFE=0, no shm/WAL.
    sqlite_src = os.path.join(ROOT, 'vendor', 'sqlite')
    if os.path.isdir(sqlite_src):
        sq_flags = CFLAGS + [
            '-DSQLITE_OS_OTHER=1', '-DSQLITE_OMIT_LOAD_EXTENSION',
            '-DSQLITE_THREADSAFE=0', '-DSQLITE_TEMP_STORE=3',
            '-DSQLITE_OMIT_WAL', '-I', sqlite_src]
        s3 = os.path.join(sqlite_src, 'sqlite3.c')
        so = os.path.join(BUILD, 'sqlite3.o')
        if not os.path.exists(so) or os.path.getmtime(s3) > os.path.getmtime(so):
            run(['gcc'] + sq_flags + ['-c', s3, '-o', so])

    # Vendored wasm3 0.5.0 — interpreter core + libc/WASI bindings into
    # wasm3.a; uvwasi/meta/tracer bindings are excluded (no libuv, no OS).
    wasm3_src = os.path.join(ROOT, 'vendor', 'wasm3-0.5.0', 'source')
    wasm3_objs = []
    if os.path.isdir(wasm3_src):
        wasm3_flags = CFLAGS + ['-U_WIN32', '-UWIN32', '-U__WIN32', '-U__WIN32__',
                                '-I', wasm3_src]
        for src in sorted(glob.glob(os.path.join(wasm3_src, '*.c'))):
            base = os.path.basename(src)
            # Driver supplies its own WASI-lite shim (m3_api_wasi wants a
            # full libc/kernel); uvwasi/meta/tracer need OS facilities.
            if base in ('m3_api_uvwasi.c', 'm3_api_meta_wasi.c',
                        'm3_api_tracer.c', 'm3_api_libc.c', 'm3_api_wasi.c'):
                continue
            lo = os.path.join(
                BUILD, 'wasm3_' + os.path.splitext(base)[0] + '.o')
            if not os.path.exists(lo) or \
               os.path.getmtime(src) > os.path.getmtime(lo):
                run(['gcc'] + wasm3_flags + ['-c', src, '-o', lo])
            wasm3_objs.append(lo)
        archive(os.path.join(BUILD, 'wasm3.a'), wasm3_objs)

    # Vendored DotNetAnywhere — .NET CIL interpreter into dna.a.
    # -DGEMINI_OS selects the freestanding branch in Compat.h (no
    # dlfcn/uio/netdb); posix/dna/dna_compat.c supplies the socket/dlopen
    # stubs. Upstream dna.c (the stock CLI driver) is excluded — posix/dna.c
    # is our driver.
    dna_src = os.path.join(ROOT, 'vendor', 'dotnetanywhere', 'dna')
    dna_objs = []
    if os.path.isdir(dna_src):
        dna_flags = CFLAGS + ['-U_WIN32', '-UWIN32', '-U__WIN32', '-U__WIN32__',
                              '-DGEMINI_OS', '-I', dna_src, '-I', POSIX_DIR]
        for src in sorted(glob.glob(os.path.join(dna_src, '*.c'))) + [
                os.path.join(POSIX_DIR, 'dna', 'dna_compat.c')]:
            if os.path.basename(src) == 'dna.c':
                continue
            lo = os.path.join(
                BUILD, 'dna_' + os.path.splitext(os.path.basename(src))[0] + '.o')
            if not os.path.exists(lo) or \
               os.path.getmtime(src) > os.path.getmtime(lo):
                run(['gcc'] + dna_flags + ['-c', src, '-o', lo])
            dna_objs.append(lo)
        archive(os.path.join(BUILD, 'dna.a'), dna_objs)

    # Vendored uJ — Dmitry Grinberg's embedded JVM (full Java bytecode:
    # exceptions, inheritance, interfaces, monitors, GC, green threads).
    # Real double/long via COMPILER_HAS_DOUBLE/COMPILER_SUPPORTS_LONG_LONG.
    # posix/jvm.c is our driver; uc_*.c/pc_main.c are board files we skip.
    uj_src = os.path.join(ROOT, 'vendor', 'uj', 'uJ')
    uj_objs = []
    if os.path.isdir(uj_src):
        uj_flags = CFLAGS + [
            '-U_WIN32', '-UWIN32', '-U__WIN32', '-U__WIN32__',
            '-DCPU_X86', '-DBOARD_PC', '-DUJ_LOG',
            '-DUJ_HEAP_SZ=524288',
            '-DUJ_FTR_SUPPORT_CLASS_FORMAT',
            '-DUJ_FTR_SUPPORT_LONG',
            '-DUJ_FTR_SUPPORT_FLOAT',
            '-DUJ_FTR_SUPPORT_DOUBLE',
            '-DUJ_FTR_SUPPORT_EXCEPTIONS',
            '-DUJ_FTR_SYNCHRONIZATION',
            '-DUJ_FTR_STRING_FEATURES',
            '-DCOMPILER_SUPPORTS_LONG_LONG',
            '-DCOMPILER_HAS_DOUBLE',
            '-I', uj_src]
        for base in ('uj', 'ujHeap', 'long64_LL', 'double64_soft'):
            src = os.path.join(uj_src, base + '.c')
            lo = os.path.join(BUILD, 'uj_' + base + '.o')
            if not os.path.exists(lo) or \
               os.path.getmtime(src) > os.path.getmtime(lo):
                run(['gcc'] + uj_flags + ['-c', src, '-o', lo])
            uj_objs.append(lo)
        archive(os.path.join(BUILD, 'uj.a'), uj_objs)

    # Vendored 8086tiny — real-mode 8086 CPU core for dosbox (GEMINI_DOS
    # selects library mode: dos86_setup/dos86_exec + our int hooks).
    d86_src = os.path.join(ROOT, 'vendor', '8086tiny', '8086tiny.c')
    d86_o = os.path.join(BUILD, 'd86.o')
    if os.path.isfile(d86_src) and (
            not os.path.exists(d86_o) or
            os.path.getmtime(d86_src) > os.path.getmtime(d86_o)):
        run(['gcc'] + CFLAGS + [
            '-U_WIN32', '-UWIN32', '-U__WIN32', '-U__WIN32__',
            '-DNO_GRAPHICS', '-DGEMINI_DOS', '-I', POSIX_DIR,
            '-c', d86_src, '-o', d86_o])

    # Files in posix/ that aren't standalone apps — shims for other builds.
    NONAPPS = {'tcc_compat.c'}
    for src in sorted(glob.glob(os.path.join(POSIX_DIR, '*.c')) +
                      glob.glob(os.path.join(POSIX_DIR, '*.cpp'))):
        if os.path.basename(src) in NONAPPS:
            continue
        # C++ apps get libshared.a + the POSIX-path flags + its include dir.
        # The archive only pulls objects the app actually references, so it's
        # free for apps that don't use it.
        extra = []
        ecflags = None
        if src.endswith('.cpp'):
            extra = [os.path.join(BUILD, 'libshared.a')]
            ecflags = ['-U_WIN32', '-UWIN32', '-I', lshared]
        if os.path.basename(src) == 'duk.c':
            # Duktape's platform layer must see the POSIX path; with _WIN32
            # defined it pulls windows.h, which we don't have.
            ecflags = ['-U_WIN32', '-UWIN32', '-U__WIN32', '-U__WIN32__']
        if os.path.basename(src) == 'lua.c':
            # Our Lua driver needs the vendor headers and the lua.a archive.
            ecflags = ['-U_WIN32', '-UWIN32', '-U__WIN32', '-U__WIN32__',
                       '-I', lua_src]
            extra = [os.path.join(BUILD, 'lua.a')] if lua_objs else []
        if os.path.basename(src) == 'qjs.c':
            ecflags = ['-U_WIN32', '-UWIN32', '-U__WIN32', '-U__WIN32__',
                       '-DEMSCRIPTEN',
                       '-include', os.path.join(POSIX_DIR, 'qjs_pre.h'),
                       '-I', qjs_src]
            extra = [os.path.join(BUILD, 'qjs.a')] if qjs_objs else []
        if os.path.basename(src) == 'wasm.c':
            ecflags = ['-U_WIN32', '-UWIN32', '-U__WIN32', '-U__WIN32__',
                       '-I', wasm3_src]
            extra = [os.path.join(BUILD, 'wasm3.a')] if wasm3_objs else []
        if os.path.basename(src) == 'dna.c':
            ecflags = ['-U_WIN32', '-UWIN32', '-U__WIN32', '-U__WIN32__',
                       '-DGEMINI_OS', '-I', dna_src]
            extra = [os.path.join(BUILD, 'dna.a')] if dna_objs else []
        if os.path.basename(src) == 'dosbox.c':
            # DOS box: 8086tiny CPU core + our int21/10/16 shim. The core is
            # compiled with GEMINI_DOS (library mode, extracted decode tables).
            ecflags = ['-U_WIN32', '-UWIN32', '-U__WIN32', '-U__WIN32__',
                       '-DNO_GRAPHICS', '-DGEMINI_DOS', '-I', POSIX_DIR]
            extra = [os.path.join(BUILD, 'd86.o')]
        if os.path.basename(src) == 'jvm.c':
            # uJ driver — needs the uJ headers and the uj.a archive, same
            # config defines the runtime objects were built with.
            ecflags = ['-U_WIN32', '-UWIN32', '-U__WIN32', '-U__WIN32__',
                       '-DCPU_X86', '-DBOARD_PC', '-DUJ_LOG',
                       '-DUJ_HEAP_SZ=524288',
                       '-DUJ_FTR_SUPPORT_CLASS_FORMAT',
                       '-DUJ_FTR_SUPPORT_LONG', '-DUJ_FTR_SUPPORT_FLOAT',
                       '-DUJ_FTR_SUPPORT_DOUBLE',
                       '-DUJ_FTR_SUPPORT_EXCEPTIONS',
                       '-DUJ_FTR_SYNCHRONIZATION',
                       '-DUJ_FTR_STRING_FEATURES',
                       '-DCOMPILER_SUPPORTS_LONG_LONG',
                       '-DCOMPILER_HAS_DOUBLE',
                       '-I', uj_src]
            extra = [os.path.join(BUILD, 'uj.a')] if uj_objs else []
        if os.path.basename(src) == 'sql.c':
            # Our SQLite driver supplies the VFS; links the amalgamation obj.
            ecflags = ['-DSQLITE_OS_OTHER=1', '-DSQLITE_OMIT_LOAD_EXTENSION',
                       '-DSQLITE_THREADSAFE=0', '-DSQLITE_TEMP_STORE=3',
                       '-DSQLITE_OMIT_WAL', '-I', sqlite_src]
            extra = [os.path.join(BUILD, 'sqlite3.o')] if \
                os.path.isdir(sqlite_src) else []
        build_app(src, extra_cflags=ecflags, extra_objs=extra)

    # Vendored upstream sources (sbase etc.): compile unmodified against the
    # compat headers in posix/vendor/, linked with compat.o + libutil objects.
    vendor = os.path.join(POSIX_DIR, 'vendor')
    vflags = ['-I' + vendor]
    compat_o = os.path.join(BUILD, 'compat.o')
    run(['gcc'] + CFLAGS + vflags + ['-c',
         os.path.join(vendor, 'compat.c'), '-o', compat_o])
    vobjs = [compat_o]
    for libsrc in sorted(glob.glob(os.path.join(vendor, 'libutil', '*.c'))):
        lo = os.path.join(BUILD, 'libutil_' +
                          os.path.splitext(os.path.basename(libsrc))[0] + '.o')
        run(['gcc'] + CFLAGS + vflags + ['-c', libsrc, '-o', lo])
        vobjs.append(lo)
    for src in sorted(glob.glob(os.path.join(vendor, '*.c'))):
        if os.path.basename(src) == 'compat.c':
            continue
        build_app(src, extra_cflags=vflags, extra_objs=vobjs)

    # Rust no_std apps — the gemini rlib is built once; each .rs under
    # posix/rust/ becomes a staticlib linked into an .ELF like the C apps.
    if os.path.isdir(os.path.join(POSIX_DIR, 'rust')):
        gemini_rlib = build_gemini_rlib()
        for src in sorted(glob.glob(os.path.join(POSIX_DIR, 'rust', '*.rs'))):
            build_rust_app(src, gemini_rlib)

    # Kotlin/JS apps — each .kt under posix/kt/ becomes a self-contained .JS
    # bundle in posix/, injected into /APPS and run by QJS.ELF.
    kt_dir = os.path.join(POSIX_DIR, 'kt')
    if os.path.isdir(kt_dir):
        for src in sorted(glob.glob(os.path.join(kt_dir, '*.kt'))):
            build_kotlin_app(src)

    # TinyGo apps — each .go under posix/go/ becomes a WASI .wasm module,
    # injected into /APPS and run by WASM.ELF.
    go_dir = os.path.join(POSIX_DIR, 'go')
    if os.path.isdir(go_dir):
        for src in sorted(glob.glob(os.path.join(go_dir, '*.go'))):
            build_go_app(src)

    # MicroPython is also a vendored multi-object runtime; build it after the
    # regular apps so its Makefile can link against the support objects above.
    build_mpy()


if __name__ == '__main__':
    main()
