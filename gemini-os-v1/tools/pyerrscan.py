import subprocess, os, glob

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CPY = os.path.join(ROOT, 'vendor', 'cpython-3.11.9')
PORT = os.path.join(ROOT, 'python_port')
CFLAGS = ['gcc', '-m32', '-ffreestanding', '-nostdlib', '-fno-builtin',
          '-fno-stack-protector', '-fno-stack-check',
          '-mno-stack-arg-probe', '-Os', '-nostdinc',
          '-isystem', 'C:/mingw64/lib/gcc/x86_64-w64-mingw32/15.2.0/include',
          '-I', os.path.join(ROOT, 'libc'),
          '-I', os.path.join(CPY, 'Include'),
          '-I', os.path.join(CPY, 'Include', 'internal'),
          '-I', PORT, '-I', CPY,
          '-DPy_BUILD_CORE', '-DPy_BUILD_CORE_MODULE',
          '-include', os.path.join(PORT, 'pyfirst.h'),
          '-DNDEBUG', '-w']

FILES = '_elementtree.c _localemodule.c bootstrap_hash.c bytearrayobject.c bytes_methods.c bytesobject.c ceval.c fileutils.c formatter_unicode.c getopt.c initconfig.c mathmodule.c pathconfig.c posixmodule.c preconfig.c pylifecycle.c pythonrun.c pytime.c sysmodule.c thread.c timemodule.c unicodeobject.c'.split()
import sys
if len(sys.argv) > 1:
    FILES = sys.argv[1:]

def find(name):
    for d in ('Python', 'Objects', 'Parser', 'Modules', 'Modules/_io'):
        p = os.path.join(CPY, d, name)
        if os.path.exists(p):
            return p
    return None

for f in FILES:
    src = find(f)
    if not src:
        print('???', f); continue
    r = subprocess.run(CFLAGS + ['-c', src, '-o', 'NUL'], capture_output=True, text=True)
    errs = {}
    for l in r.stderr.splitlines():
        if 'error' in l.lower():
            key = l.split('error:')[-1].strip()[:70]
            if key not in errs:
                errs[key] = l.strip()[:150]
    print('===', f)
    for k in list(errs)[:10]:
        print('  ', errs[k])
