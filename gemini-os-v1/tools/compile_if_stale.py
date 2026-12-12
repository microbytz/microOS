#!/usr/bin/env python3
"""Compile a C file only when the object is missing or older than the source
(or any extra dependency). Used by build.bat for the huge generated snapshot
objects, whose gcc reparse dominates kernel iteration time.

usage: python tools/compile_if_stale.py <out.o> <src.c> [extra deps...]

Compiler flags come from the CFLAGS env var (build.bat sets it), falling back
to the standard kernel/freestanding set.
"""
import os
import subprocess
import sys

DEFAULT_CFLAGS = ('-m32 -ffreestanding -mgeneral-regs-only -mno-80387 '
                  '-DNETWORK_ENABLED')


def mt(p):
    try:
        return os.path.getmtime(p)
    except OSError:
        return -1


def main():
    if len(sys.argv) < 3:
        sys.exit('usage: compile_if_stale.py <out.o> <src.c> [deps...]')
    out, src, deps = sys.argv[1], sys.argv[2], sys.argv[3:]
    if os.path.exists(out):
        ot = mt(out)
        if ot >= mt(src) and all(ot >= mt(d) for d in deps):
            print(f'[cistale] {out} up to date')
            return 0
    flags = os.environ.get('CFLAGS', DEFAULT_CFLAGS).split()
    print(f'[cistale] compiling {src}')
    return subprocess.call(['gcc'] + flags + ['-c', src, '-o', out])


if __name__ == '__main__':
    sys.exit(main())
