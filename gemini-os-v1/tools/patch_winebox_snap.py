import re, sys

# Patch guest-file payload arrays in apps_snapshot.c after rebuilding the
# host copy. Arrays are numbered by enumeration order, so resolve each
# guest name -> app_file_* array dynamically (they shift whenever files
# are added/removed from posix/). Usage:
#   python tools/patch_winebox_snap.py [GUEST=host ...]
# Default: refresh WINEBOX.ELF from posix/WINEBOX.ELF.
src_path = 'apps_snapshot.c'
src = open(src_path, encoding='utf8').read()

pairs = [a.split('=', 1) for a in sys.argv[1:]] or [
    ('WINEBOX.ELF', 'posix/WINEBOX.ELF')]

for guest, host in pairs:
    m = re.search(r'inject\(apps_dir,\s*"%s",\s*(app_\w+),' % re.escape(guest), src)
    if not m:
        sys.exit('no inject() line for %s' % guest)
    arr = m.group(1)
    d = open(host, 'rb').read()
    body = '\n'.join('    ' + ','.join('0x%02X' % b for b in d[i:i + 16]) + ','
                     for i in range(0, len(d), 16))
    pat = re.compile(r'(%s\[\]\s*=\s*\{)\n.*?\n\};' % re.escape(arr), re.S)
    mm = pat.search(src)
    if not mm:
        sys.exit('array %s not found' % arr)
    src = src[:mm.start()] + mm.group(1) + '\n' + body + '\n};' + src[mm.end():]
    print('patched %s (%s) %d bytes' % (arr, guest, len(d)))

open(src_path, 'w', encoding='utf8').write(src)
