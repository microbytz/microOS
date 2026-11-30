#!/usr/bin/env python3
"""Build posix/KOTLIN.PAK — Kotlin/JVM classes for uJ.

Pipeline:
  1. javac the Java-side stubs (java/ktrt/**) — kotlin.jvm.internal.Intrinsics
     no-op checks and kotlin.io.ConsoleKt println/print backed by uj.lang.RT.
  2. javac the uJ RT classes (vendor RT/real) — picks up our patched
     StringBuilder (append(I)/(D)/(J)/(Z) for Kotlin string templates).
  3. kotlinc-jvm the .kt sources (posix/ktjvm/) at -jvm-target 1.8,
     -Xstring-concat=inline, -Xlambdas=class — uJ has no invokedynamic.
  4. Pack everything uJ-format (UInt24-BE len + .class bytes): first entry is
     the Kotlin file facade class declaring main()V, then Kotlin classes,
     stubs, and the java.lang RT set.

Requires: JDK javac on PATH, kotlinc-jvm in <workspace>/kotlinc/bin.
"""

import glob
import os
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KTRT = os.path.join(ROOT, 'java', 'ktrt')
KTJVM = os.path.join(ROOT, 'posix', 'ktjvm')
RT_REAL = os.path.join(ROOT, 'vendor', 'uj', 'uJ', 'BUILDENV', 'RT', 'real')
RT_FAKE = os.path.join(ROOT, 'vendor', 'uj', 'uJ', 'BUILDENV', 'RT', 'fake')
BUILD = os.path.join(ROOT, 'posix_build', 'ktjvm')
OUT = os.path.join(ROOT, 'posix', 'KOTLIN.PAK')

RT_SOURCES = [
    'java/lang/String.java',
    'java/lang/StringBuilder.java',
    'java/lang/Throwable.java',
    'java/lang/Exception.java',
    'java/lang/Runnable.java',
    'java/lang/Thread.java',
]
FAKE_SOURCES = ['uj/lang/MiniString.java', 'uj/lang/RT.java']
RT_CLASSES = [
    'java/lang/String.class', 'java/lang/StringBuilder.class',
    'java/lang/Throwable.class', 'java/lang/Exception.class',
    'java/lang/Runnable.class', 'java/lang/Thread.class',
]


def run(cmd):
    print('+', ' '.join(cmd))
    if subprocess.call(cmd) != 0:
        sys.exit('command failed')


def find_kotlinc_jvm():
    home = os.path.join(os.path.dirname(ROOT), 'kotlinc')
    exe = os.path.join(home, 'bin', 'kotlinc-jvm.bat')
    return (exe if os.path.exists(exe) else 'kotlinc-jvm'), home


def main():
    os.makedirs(BUILD, exist_ok=True)
    ktc = os.path.join(BUILD, 'classes')
    rtc = os.path.join(BUILD, 'rt')
    os.makedirs(ktc, exist_ok=True)
    os.makedirs(rtc, exist_ok=True)

    stubs = sorted(glob.glob(os.path.join(KTRT, '**', '*.java'), recursive=True))
    rt_src = [os.path.join(RT_REAL, s) for s in RT_SOURCES] + \
             [os.path.join(RT_FAKE, s) for s in FAKE_SOURCES]
    kts = sorted(glob.glob(os.path.join(KTJVM, '*.kt')))
    if not kts:
        sys.exit('no .kt sources in ' + KTJVM)

    # RT classes first (StringBuilder patch included); stubs reference
    # uj.lang.MiniString/RT — resolvable via the just-compiled rt dir.
    run(['javac', '-source', '8', '-target', '8', '-nowarn', '-d', rtc] + rt_src)
    run(['javac', '-source', '8', '-target', '8', '-nowarn',
         '-cp', rtc, '-d', ktc] + stubs)

    kotlinc, home = find_kotlinc_jvm()
    run([kotlinc, '-jvm-target', '1.8',
         '-Xstring-concat=inline', '-Xlambdas=class',
         '-nowarn', '-classpath', rtc, '-d', ktc] + kts)

    # Pack: main facade class first — <Name>Kt.class for the first .kt file.
    main_cls = os.path.splitext(os.path.basename(kts[0]))[0].capitalize() + 'Kt.class'
    classes = sorted(glob.glob(os.path.join(ktc, '**', '*.class'), recursive=True))
    classes.sort(key=lambda p: (os.path.basename(p) != main_cls, p))
    pak = bytearray()
    n = 0
    for f in classes + [os.path.join(rtc, c) for c in RT_CLASSES]:
        b = open(f, 'rb').read()
        if len(b) > 0xFFFFFF:
            sys.exit('class too big: ' + f)
        pak += bytes(((len(b) >> 16) & 0xFF, (len(b) >> 8) & 0xFF, len(b) & 0xFF))
        pak += b
        n += 1
        print('  pack %s (%d bytes)' % (os.path.relpath(f, ROOT), len(b)))
    open(OUT, 'wb').write(pak)
    print('wrote %s (%d bytes, %d classes)' % (OUT, len(pak), n))


if __name__ == '__main__':
    main()
