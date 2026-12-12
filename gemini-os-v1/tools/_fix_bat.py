raw = open('build.bat', 'rb').read()
# the heredoc mangled \b into a literal backspace byte (0x08); repair both
# occurrences of the csc script path
broken = b'tools\x08uild_cs.py'
fixed = b'tools\\build_cs.py'
n = raw.count(broken)
raw = raw.replace(broken, fixed)
# also handle the case where the backspace shows as literal chars
if b'toolsuild_cs.py' in raw:
    n += raw.count(b'toolsuild_cs.py')
    raw = raw.replace(b'toolsuild_cs.py', fixed)
open('build.bat', 'wb').write(raw)
print('repaired %d occurrence(s)' % n)
# verify
for line in raw.split(b'\r\n'):
    if b'build_cs' in line:
        print(repr(line))
