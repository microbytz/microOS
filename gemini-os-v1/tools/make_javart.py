#!/usr/bin/env python3
"""Build posix/JAVA.PAK — uJ's packed-class format.

Format: repeat { UInt24 big-endian length; that many bytes of .class data }.
The FIRST entry is the main class (the one ujThreadGoto(main,"main","()V")
is invoked on). Superclass/interface order doesn't matter — jvm.c retries
loads that fail with UJ_ERR_DEPENDENCY_MISSING.

Rebuild the runtime classes from BUILDENV/RT/real if they change, or just
repack the prebuilt .class files vendored there.
"""

import os, sys, glob

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RT   = os.path.join(ROOT, 'vendor', 'uj', 'uJ', 'BUILDENV', 'RT', 'real')
JAVA = os.path.join(ROOT, 'java')
OUT  = os.path.join(ROOT, 'posix', 'JAVA.PAK')

# RT classes uJ needs for String/exception/threading support (Object,
# MiniString and uj.lang.RT are compiled into the VM itself).
RT_CLASSES = [
    'java/lang/String.class',
    'java/lang/StringBuilder.class',
    'java/lang/Throwable.class',
    'java/lang/Exception.class',
    'java/lang/Runnable.class',
    'java/lang/Thread.class',
]

def main():
    files = []

    # user classes first — index 0 must declare main()V. Top-level classes
    # (no '$') come before their inner classes; the named main goes first.
    user = sorted(glob.glob(os.path.join(JAVA, '*.class')),
                  key=lambda p: ('$' in os.path.basename(p),
                                 os.path.basename(p) != 'JTest.class',
                                 os.path.basename(p)))
    files.extend(user)
    for rel in RT_CLASSES:
        p = os.path.join(RT, rel)
        if os.path.isfile(p):
            files.append(p)
        else:
            print('make_javart: missing %s' % rel, file=sys.stderr)

    if not files:
        print('make_javart: no class files found (compile java/*.java first)',
              file=sys.stderr)
        sys.exit(1)

    out = bytearray()
    for f in files:
        b = open(f, 'rb').read()
        if len(b) > 0xFFFFFF:
            sys.exit('class too big: %s' % f)
        out += bytes(((len(b) >> 16) & 0xFF, (len(b) >> 8) & 0xFF, len(b) & 0xFF))
        out += b
        print('  pack %s (%d bytes)' % (os.path.basename(f), len(b)))

    open(OUT, 'wb').write(out)
    print('wrote %s (%d bytes, %d classes)' % (OUT, len(out), len(files)))

if __name__ == '__main__':
    main()
