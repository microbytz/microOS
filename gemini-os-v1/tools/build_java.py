#!/usr/bin/env python3
"""build_java.py — compile java/**/*.java and pack uJ-format .PAK files.

Pipeline:
  1. javac everything in ONE invocation: user classes (java/*.java,
     java/gemini/os/*.java) plus the uJ RT sources (vendored java.lang/*
     shadow the JDK's — required, since uJ's String has the Xlen_/XbyteAt_
     MiniString API real java.lang lacks). -source/-target 8: uJ has no
     invokedynamic and only understands pre-lambda bytecode shapes.
  2. Pack JAVA.PAK (main: JTest) and JGFX.PAK (main: JGfx) in uJ format:
     repeat { UInt24 big-endian length; .class bytes }. First entry must
     declare main()V. gemini/os/GemNative.class is EXCLUDED — it's a
     compile-time stub; the VM supplies the native implementation.

Requires javac on PATH (any JDK 8+; tested on JDK 21).
"""

import glob
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
JAVA = os.path.join(ROOT, 'java')
BUILD = os.path.join(ROOT, 'java_build')
RT_REAL = os.path.join(ROOT, 'vendor', 'uj', 'uJ', 'BUILDENV', 'RT', 'real')
RT_FAKE = os.path.join(ROOT, 'vendor', 'uj', 'uJ', 'BUILDENV', 'RT', 'fake')
POSIX = os.path.join(ROOT, 'posix')

RT_SOURCES = [
    os.path.join(RT_REAL, 'java', 'lang', s) for s in
    ('String.java', 'StringBuilder.java', 'Throwable.java',
     'Exception.java', 'Runnable.java', 'Thread.java')
] + [
    os.path.join(RT_FAKE, 'uj', 'lang', s) for s in
    ('MiniString.java', 'RT.java')
]

# classes every pack needs beyond user code
RT_CLASSES = [
    os.path.join('java', 'lang', c) for c in
    ('String.class', 'StringBuilder.class', 'Throwable.class',
     'Exception.class', 'Runnable.class', 'Thread.class')
]
EXCLUDE = {os.path.join('gemini', 'os', 'GemNative.class')}


def find_javac():
    j = shutil.which('javac')
    if j:
        return j
    for base in (r'C:\Program Files\Eclipse Adoptium', r'C:\Program Files\Java'):
        if os.path.isdir(base):
            for root, _dirs, files in os.walk(base):
                if 'javac.exe' in files:
                    return os.path.join(root, 'javac.exe')
    return None


def pack(out_path, main_rel, user_rels):
    entries = [main_rel] + [r for r in user_rels if r != main_rel] + RT_CLASSES
    blob = bytearray()
    count = 0
    for rel in entries:
        p = os.path.join(BUILD, rel)
        if not os.path.isfile(p):
            print('[java] ERROR: missing compiled class %s' % rel)
            return 1
        b = open(p, 'rb').read()
        blob += bytes(((len(b) >> 16) & 0xFF, (len(b) >> 8) & 0xFF, len(b) & 0xFF))
        blob += b
        count += 1
    open(out_path, 'wb').write(blob)
    print('[java] wrote %s (%d bytes, %d classes)'
          % (os.path.basename(out_path), len(blob), count))
    return 0


def main():
    javac = find_javac()
    if not javac:
        print('[java] no javac found — skipping Java builds')
        return 0  # optional on hosts without a JDK

    user_src = sorted(glob.glob(os.path.join(JAVA, '*.java'))) + \
        sorted(glob.glob(os.path.join(JAVA, 'gemini', 'os', '*.java')))
    if not user_src:
        print('[java] no user sources in java/ — nothing to do')
        return 0

    # incremental: skip when newest source is older than both packs
    newest = max(os.path.getmtime(s) for s in user_src + RT_SOURCES +
                 [os.path.abspath(__file__)])
    packs = [os.path.join(POSIX, 'JAVA.PAK'), os.path.join(POSIX, 'JGFX.PAK')]
    if all(os.path.exists(p) and os.path.getmtime(p) >= newest for p in packs):
        return 0

    if os.path.isdir(BUILD):
        shutil.rmtree(BUILD)
    os.makedirs(BUILD)

    cmd = [javac, '-source', '8', '-target', '8', '-nowarn', '-Xlint:-options',
           '-encoding', 'utf-8', '-d', BUILD] + user_src + RT_SOURCES
    print('[java] javac %d sources' % (len(user_src) + len(RT_SOURCES)))
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout)
        print(r.stderr)
        print('[java] ERROR: javac failed')
        return 1

    # collect compiled user classes (relative paths, OS separators)
    user_rels = []
    for root, _dirs, files in os.walk(BUILD):
        for f in sorted(files):
            if f.endswith('.class'):
                rel = os.path.relpath(os.path.join(root, f), BUILD)
                if rel not in EXCLUDE and not rel.startswith('java' + os.sep) \
                   and not rel.startswith('uj' + os.sep):
                    user_rels.append(rel)

    rc = pack(packs[0], 'JTest.class', [r for r in user_rels
                                        if r.startswith('JTest')])
    rc |= pack(packs[1], 'JGfx.class', [r for r in user_rels
                                        if not r.startswith('JTest')])
    return rc


if __name__ == '__main__':
    sys.exit(main())
