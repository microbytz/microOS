#!/usr/bin/env python3
"""build_ts.py — compile posix/ts/*.ts (except .d.ts) into posix/*.JS with
full typechecking via the vendored TypeScript compiler (tools/tscomp,
typescript@5.6.3). Output runs under QJS.ELF — module:none scripts targeting
ES2020, which QuickJS 2024-01 fully supports.

Requires node on PATH. tools/tscompile.cjs does the actual compile; the
gemini.d.ts declarations are part of every program so gemini.* is typed.
"""
import glob
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
POSIX = os.path.join(ROOT, 'posix')
TS_SRC = os.path.join(POSIX, 'ts')
TSCOMP = os.path.join(ROOT, 'tools', 'tscomp', 'node_modules', 'typescript')


def main():
    if not shutil.which('node'):
        print('[ts] no node found — skipping TypeScript builds')
        return 0
    if not os.path.isdir(TSCOMP):
        print('[ts] tools/tscomp typescript not installed — skipping '
              '(npm install typescript@5.6.3 in tools/tscomp)')
        return 0

    failed = 0
    for src in sorted(glob.glob(os.path.join(TS_SRC, '*.ts'))):
        if src.endswith('.d.ts'):
            continue
        base = os.path.splitext(os.path.basename(src))[0].upper()
        out = os.path.join(POSIX, base + '.JS')
        deps = [src, os.path.join(TS_SRC, 'gemini.d.ts'),
                os.path.join(ROOT, 'tools', 'tscompile.cjs')]
        if os.path.exists(out):
            out_t = os.path.getmtime(out)
            if all(os.path.getmtime(d) <= out_t for d in deps):
                continue
        r = subprocess.run(['node', os.path.join(ROOT, 'tools', 'tscompile.cjs'),
                            src, out], capture_output=True, text=True)
        if r.returncode != 0 or not os.path.exists(out):
            print(r.stdout)
            print(r.stderr)
            print('[ts] ERROR compiling %s' % src)
            failed = 1
        else:
            print('[ts] %s -> %s.JS' % (base.lower(), base))
    return failed


if __name__ == '__main__':
    sys.exit(main())
