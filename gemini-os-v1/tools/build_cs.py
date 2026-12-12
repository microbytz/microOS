#!/usr/bin/env python3
"""build_cs.py — compile C# programs (posix/cs/*.cs) into .NET assemblies
(posix/*.EXE) runnable under DNA.ELF (DotNetAnywhere).

Assemblies are compiled with /nostdlib directly against posix/CORLIB.DLL —
DNA's own mscorlib implementation — so the compiler rejects any API the
runtime doesn't actually implement (e.g. string.ToCharArray, FileStream.Write
— see corlib source under vendor/dotnetanywhere/corlib for the real surface).

The .NET Framework 2.0 csc.exe that ships with Windows is preferred
(DNA corlib is .NET 2.0-era); v4.x compilers work too since the CLR header
version is not checked by DNA.
"""
import glob
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
POSIX = os.path.join(ROOT, 'posix')
CS_SRC = os.path.join(POSIX, 'cs')
CORLIB = os.path.join(POSIX, 'CORLIB.DLL')

CSC_CANDIDATES = [
    r'C:\Windows\Microsoft.NET\Framework\v2.0.50727\csc.exe',
    r'C:\Windows\Microsoft.NET\Framework\v4.0.30319\csc.exe',
    r'C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe',
]


def find_csc():
    for path in CSC_CANDIDATES:
        if os.path.exists(path):
            return path
    return None


def main():
    csc = find_csc()
    if not csc:
        print('[cs] no .NET Framework csc.exe found — skipping C# builds')
        return 0  # not fatal: C# is optional on hosts without a compiler
    if not os.path.exists(CORLIB):
        print('[cs] ERROR: posix/CORLIB.DLL missing (needed as reference)')
        return 1

    # Sources named *.dll.cs compile to libraries (GEMINIOS.DLL etc);
    # everything else compiles to a .EXE executable. Libraries build first
    # so executables can reference them.
    srcs = sorted(glob.glob(os.path.join(CS_SRC, '*.cs')))
    libs = [s2 for s2 in srcs if s2.lower().endswith('.dll.cs')]
    exes = [s2 for s2 in srcs if not s2.lower().endswith('.dll.cs')]

    failed = 0
    built_libs = []
    for src in libs + exes:
        is_lib = src in libs
        if is_lib:
            base = os.path.basename(src)[:-len('.dll.cs')].upper()
            ext, target = '.DLL', 'library'
        else:
            base = os.path.splitext(os.path.basename(src))[0].upper()
            ext, target = '.EXE', 'exe'
        out = os.path.join(POSIX, base + ext)
        deps = [src, CORLIB] + built_libs
        if os.path.exists(out):
            out_t = os.path.getmtime(out)
            if all(os.path.getmtime(d) <= out_t for d in deps):
                continue
        cmd = [csc, '-nologo', '-nostdlib', '-reference:' + CORLIB]
        for lib in built_libs:
            cmd.append('-reference:' + lib)
        cmd += ['-target:' + target, '-out:' + out, src]
        print('[cs] %s -> %s%s' % (base.lower(), base, ext))
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0 or not os.path.exists(out):
            print(r.stdout)
            print(r.stderr)
            print('[cs] ERROR compiling %s' % src)
            failed = 1
        elif is_lib:
            built_libs.append(out)
    return failed


if __name__ == '__main__':
    sys.exit(main())
