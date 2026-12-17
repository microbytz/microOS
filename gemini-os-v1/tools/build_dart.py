#!/usr/bin/env python3
"""build_dart.py — compile posix/dart/*.dart into posix/*.JS with the Dart
SDK's dart2js (via `dart compile js -O2`). The output is plain ES5 JavaScript
and runs under QJS.ELF — no on-device Dart runtime needed.

Dart SDK discovery order:
  1. $DART (path to the dart executable)
  2. $DART_SDK/bin/dart[.exe]
  3. ../dart-sdk/bin/dart[.exe] relative to the workspace root
     (i.e. a dart-sdk/ dir next to gemini-os-v1/)

Missing SDK -> skip with a notice (same pattern as build_ts.py's node check).
"""
import glob
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
POSIX = os.path.join(ROOT, 'posix')
DART_SRC = os.path.join(POSIX, 'dart')


def find_dart():
    cand = os.environ.get('DART')
    if cand and os.path.exists(cand):
        return cand
    sdk = os.environ.get('DART_SDK')
    if sdk:
        for name in ('dart.exe', 'dart'):
            p = os.path.join(sdk, 'bin', name)
            if os.path.exists(p):
                return p
    # ../dart-sdk relative to the repo root = workspace-level SDK dir.
    for base in (os.path.dirname(ROOT), ROOT):
        for name in ('dart.exe', 'dart'):
            p = os.path.join(base, 'dart-sdk', 'bin', name)
            if os.path.exists(p):
                return p
    return None


def main():
    dart = find_dart()
    if not dart:
        print('[dart] no Dart SDK found (set DART or DART_SDK, or unpack '
              'dartsdk-windows-x64-release.zip as ../dart-sdk) — skipping')
        return 0

    failed = 0
    for src in sorted(glob.glob(os.path.join(DART_SRC, '*.dart'))):
        # '_' prefixed files are shared libraries (e.g. _gemini.dart),
        # not entry points.
        if os.path.basename(src).startswith('_'):
            continue
        base = os.path.splitext(os.path.basename(src))[0].upper()
        out = os.path.join(POSIX, base + '.JS')
        deps = [src, os.path.abspath(__file__)]
        if os.path.exists(out):
            out_t = os.path.getmtime(out)
            if all(os.path.getmtime(d) <= out_t for d in deps):
                continue
        r = subprocess.run(
            [dart, 'compile', 'js', '-O2', '--no-source-maps',
             '-o', out, src],
            capture_output=True, text=True)
        # dart2js leaves .js.deps/.js.map siblings; only the .js ships.
        for junk in (out + '.map', out + '.deps'):
            if os.path.exists(junk):
                os.remove(junk)
        if r.returncode != 0 or not os.path.exists(out):
            print(r.stdout)
            print(r.stderr)
            print('[dart] ERROR compiling %s' % src)
            failed = 1
        else:
            print('[dart] %s -> %s.JS (%d bytes)' %
                  (base.lower(), base, os.path.getsize(out)))
    return failed


if __name__ == '__main__':
    sys.exit(main())
