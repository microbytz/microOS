"""build_python.py - compile CPython 3.11 for Gemini OS.

Strategy: compile everything needed with the gemini gcc -m32 pipeline into
python_build/*.o, archive python.a, link PYTHON.ELF like any posix app.
Errors are reported in bulk so the porting grind iterates fast.
"""
import os, sys, glob, subprocess, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# regenerate frozen module blobs from the vendored Lib with the host python
_frz = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'freeze_stdlib.py')
subprocess.run([sys.executable, _frz], check=True)

CPY = os.path.join(ROOT, 'vendor', 'cpython-3.11.9')
BUILD = os.path.join(ROOT, 'python_build')
PORT = os.path.join(ROOT, 'python_port')
LIBC = os.path.join(ROOT, 'libc')
os.makedirs(BUILD, exist_ok=True)

CFLAGS = ['-m32', '-ffreestanding', '-nostdlib', '-fno-builtin',
          '-fno-stack-protector', '-fno-stack-check',
          '-mno-stack-arg-probe', '-Os', '-nostdinc',
          '-isystem', 'C:/mingw64/bin/../lib/gcc/x86_64-w64-mingw32/15.2.0/include', '-I' + LIBC,
          '-I' + os.path.join(CPY, 'Include'),
          '-I' + os.path.join(CPY, 'Include', 'internal'),
          '-I' + PORT, '-I' + CPY,
          '-DPy_BUILD_CORE', '-DPy_BUILD_CORE_MODULE',
          '-U_WIN32', '-U_WIN64', '-U__MINGW32__', '-U__MINGW64__', '-UMSVC',
          '-include', os.path.join(PORT, 'pyfirst.h'),
          '-DNDEBUG', '-w']  # -w: upstream is warning-noisy on a foreign libc

def python_sources():
    excl = ('dynload_shlib', 'dynload_hpux', 'dynload_win', 'dynload_aix',
            'frozenmain', 'frozen.c', 'dup2', 'python.o', 'emscripten_signal')
    out = []
    for f in sorted(glob.glob(os.path.join(CPY, 'Python', '*.c'))):
        base = os.path.basename(f)
        if any(x in base for x in excl):
            continue
        out.append(f)
    out += sorted(glob.glob(os.path.join(CPY, 'Objects', '*.c')))
    out += sorted(glob.glob(os.path.join(CPY, 'Parser', '*.c')))
    return out

def module_sources():
    mods = [
        '_abc.c', '_codecsmodule.c', '_collectionsmodule.c',
        '_functoolsmodule.c', '_operator.c', '_stat.c', '_sre/sre.c',
        'symtablemodule.c', '_tracemalloc.c', '_weakref.c',
        'atexitmodule.c', 'errnomodule.c', 'posixmodule.c',
        'timemodule.c', 'mathmodule.c',
        'itertoolsmodule.c', '_struct.c', '_randommodule.c',
        '_bisectmodule.c', '_heapqmodule.c', '_json.c',
        '_pickle.c', '_datetime.c', 'binascii.c', 'cmathmodule.c',
        'faulthandler.c', '_opcode.c', '_contextvarsmodule.c',
        '_queuemodule.c', '_statisticsmodule.c', 'arraymodule.c',
        '_csv.c', 'gcmodule.c', 'getpath.c', 'getbuildinfo.c',
        '_threadmodule.c',
    ]
    # only include what exists; _ctypes_test/xxsubtype dropped later if trouble
    out = []
    for m in mods:
        p = os.path.join(CPY, 'Modules', m)
        if os.path.exists(p):
            out.append(p)
    for f in sorted(glob.glob(os.path.join(CPY, 'Modules', '_io', '*.c'))):
        if 'winconsoleio' not in f:
            out.append(f)
    # xxmodule templates and test modules are never wanted
    out = [f for f in out if '_ctypes_test' not in f and 'xxsubtype' not in f]
    return out

def compile_one(src):
    base = os.path.basename(src)[:-2]
    tag = os.path.basename(os.path.dirname(src))
    obj = os.path.join(BUILD, (tag + '_' if tag in ('Python', 'Objects', 'Parser', '_io', 'Modules') else '') + base + '.o')
    # avoid collisions: use full-path-derived name
    if src.startswith(PORT):
        rel = 'port_' + base
    else:
        rel = os.path.relpath(src, CPY).replace(chr(92), '_').replace('/', '_')[:-2].lstrip('._')
    obj = os.path.join(BUILD, rel + '.o')
    deps = [src]
    if base == 'frozen':
        # generated frozen tables/blobs are inputs too — otherwise frozen.o
        # stays stale forever and the stdlib frozen set never updates
        deps += [os.path.join(PORT, 'frozen_data.h'),
                 os.path.join(PORT, 'frozen_stdlib.inc')]
    newest = 0
    for d in deps:
        try:
            newest = max(newest, os.path.getmtime(d))
        except OSError:
            pass
    if os.path.exists(obj) and os.path.getmtime(obj) > newest:
        return obj, None
    cmd = ['gcc'] + CFLAGS + ['-c', src, '-o', obj]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        return obj, (src, r.stderr)
    return obj, None

def main():
    srcs = python_sources() + module_sources()
    srcs.append(os.path.join(PORT, 'frozen.c'))
    srcs.append(os.path.join(PORT, 'pycompat.c'))
    srcs.append(os.path.join(PORT, 'geminimod.c'))
    srcs.append(os.path.join(PORT, 'config.c'))
    print(f'compiling {len(srcs)} files')
    objs = []
    fails = []
    t0 = time.time()
    from concurrent.futures import ThreadPoolExecutor
    results = list(ThreadPoolExecutor(max_workers=8).map(compile_one, srcs))
    for obj, err in results:
        if err:
            fails.append(err)
        else:
            objs.append(obj)
    print(f'compiled {len(objs)} ok, {len(fails)} failed in {time.time()-t0:.1f}s')
    # group failures by first error line
    for src, errtext in fails[:int(os.environ.get('SHOW', '8'))]:
        lines = [l for l in errtext.splitlines() if 'error' in l.lower()]
        print('===', os.path.basename(src))
        for l in lines[:6]:
            print('   ', l.strip()[:160])
    if fails:
        names = ' '.join(sorted(set(os.path.basename(f[0]) for f in fails)))
        print('FAILED FILES:', names)
    if fails:
        sys.exit(1)
    # all compiles passed: link phase
    sup = link_support_objects()
    if sup:
        ok = link_python(*sup)
        sys.exit(0 if ok else 2)
    sys.exit(3)


def link_python(libc_o, setjmp_o, crt0_o):
    objs = sorted(glob.glob(os.path.join(BUILD, '*.o')))
    ar = os.path.join(BUILD, 'python.a')
    if os.path.exists(ar):
        os.unlink(ar)
    r = subprocess.run(['ar', 'rcs', ar] + objs, capture_output=True, text=True)
    if r.returncode:
        print('ar failed:', r.stderr[:500]); return False
    # driver: pymain.o compiled from python_port/pymain.c
    drv = os.path.join(PORT, 'pymain.c')
    drv_o = os.path.join(BUILD, 'pymain.o')
    r = subprocess.run(['gcc'] + CFLAGS + ['-c', drv, '-o', drv_o], capture_output=True, text=True)
    if r.returncode:
        print('driver compile failed:'); print(r.stderr[:2000]); return False
    LDSCRIPT = os.path.join(ROOT, 'tools', 'posix.ld')
    pe = os.path.join(BUILD, 'python.tmp.exe')
    cmd = ['ld', '-m', 'i386pe', '--image-base', '0', '-T', LDSCRIPT,
           crt0_o, libc_o, setjmp_o, drv_o, '--start-group', ar, '--end-group', '-o', pe]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        print('LINK FAILED:')
        print(r.stderr[:6000])
        return False
    elf = os.path.join(ROOT, 'posix', 'PYTHON.ELF')
    r = subprocess.run(['objcopy', '-O', 'elf32-i386', pe, elf], capture_output=True, text=True)
    if r.returncode:
        print('objcopy failed:', r.stderr[:500]); return False
    print('PYTHON.ELF linked:', os.path.getsize(elf), 'bytes')
    return True

def link_support_objects():
    libc_c = os.path.join(LIBC, 'libc.c')
    libc_o = os.path.join(BUILD, 'gemlibc.o')
    r = subprocess.run(['gcc', '-m32', '-ffreestanding', '-nostdlib', '-fno-builtin',
                        '-fno-stack-protector', '-mno-stack-arg-probe', '-Os',
                        '-nostdinc', '-I' + LIBC,
                        '-isystem', 'C:/mingw64/bin/../lib/gcc/x86_64-w64-mingw32/15.2.0/include',
                        '-w', '-c', libc_c, '-o', libc_o], capture_output=True, text=True)
    if r.returncode:
        print('libc compile failed:'); print(r.stderr[:1500]); return None
    setjmp_o = os.path.join(BUILD, 'setjmp.o')
    subprocess.run(['nasm', '-f', 'win32', os.path.join(LIBC, 'setjmp.asm'), '-o', setjmp_o], capture_output=True)
    crt0_o = os.path.join(BUILD, 'crt0.o')
    subprocess.run(['nasm', '-f', 'win32', os.path.join(LIBC, 'crt0.asm'), '-o', crt0_o], capture_output=True)
    return libc_o, setjmp_o, crt0_o

if __name__ == '__main__':
    main()
