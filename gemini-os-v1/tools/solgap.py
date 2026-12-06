# Gap analysis: which of SOL.EXE/CARDS.DLL imports are missing from winebox.
import re, sys
try:
    import pefile
except ImportError:
    sys.exit('pip install pefile')

src = open('posix/winebox.c', encoding='utf8', errors='replace').read()
have = set(re.findall(r'"([A-Za-z_][A-Za-z0-9_]{2,40})"', src))

for f in ('posix/SOL.EXE', 'posix/CARDS.DLL'):
    pe = pefile.PE(f)
    print('==', f)
    for entry in pe.DIRECTORY_ENTRY_IMPORT:
        dll = entry.dll.decode()
        miss = [i.name.decode() for i in entry.imports
                if i.name and i.name.decode() not in have]
        total = len([i for i in entry.imports if i.name])
        print('%s: %d/%d missing' % (dll, len(miss), total))
        if miss:
            print('  ', ' '.join(miss))
