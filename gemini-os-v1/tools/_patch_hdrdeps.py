import io, re

p = 'tools/build_posix.py'
s = io.open(p, encoding='utf-8', errors='replace').read()

# Scan each app's local #include "x.h" files as rebuild inputs, so edits to
# shared headers like posix/gemkit.h rebuild the apps that use them.
old = """    inputs = [src, LDSCRIPT, os.path.join(LIBC, 'libc.c'),
              os.path.join(LIBC, 'crt0.asm'), os.path.join(LIBC, 'setjmp.asm')
              ] + list(extra_objs or [])"""
new = """    inputs = [src, LDSCRIPT, os.path.join(LIBC, 'libc.c'),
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
        pass"""
assert old in s, 'inputs block not found'
s = s.replace(old, new, 1)
if not re.search(r'^import glob, os, struct, subprocess, sys', s, re.M):
    pass
if 'import re' not in s.split('\n')[10]:
    s = s.replace('import glob, os, struct, subprocess, sys',
                  'import glob, os, re, struct, subprocess, sys', 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('build_posix.py header deps ok')
