# freeze_stdlib.py - regenerate python_port/frozen_stdlib.inc + blob data.
# Marshal-compiles selected stdlib modules with the HOST python (must be
# 3.11.x for marshal compatibility with the 3.11.9 target) and emits the
# frozen table fragment included by frozen.c. ASCII-only output.
import io, marshal, os, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIB = os.path.join(ROOT, 'vendor', 'cpython-3.11.9', 'Lib')
OUT = os.path.join(ROOT, 'python_port')

# (module-name, relpath-under-Lib, is_package)
# Keep additive-only: bootstrap-critical set first, convenience after.
MODS = [
    ('abc', 'abc.py', 0),
    ('codecs', 'codecs.py', 0),
    ('io', 'io.py', 0),
    ('encodings', 'encodings/__init__.py', 1),
    ('encodings.aliases', 'encodings/aliases.py', 0),
    ('encodings.utf_8', 'encodings/utf_8.py', 0),
    ('encodings.ascii', 'encodings/ascii.py', 0),
    ('encodings.latin_1', 'encodings/latin_1.py', 0),
    ('os', 'os.py', 0),
    ('posixpath', 'posixpath.py', 0),
    ('genericpath', 'genericpath.py', 0),
    ('stat', 'stat.py', 0),
    ('types', 'types.py', 0),
    ('_weakrefset', '_weakrefset.py', 0),
    ('_collections_abc', '_collections_abc.py', 0),
    ('warnings', 'warnings.py', 0),
    ('traceback', 'traceback.py', 0),
    ('linecache', 'linecache.py', 0),
    ('functools', 'functools.py', 0),
    ('keyword', 'keyword.py', 0),
    ('reprlib', 'reprlib.py', 0),
    # --- expansion: demo-ready conveniences ---
    ('collections', 'collections/__init__.py', 1),
    ('enum', 'enum.py', 0),
    ('string', 'string.py', 0),
    ('json', 'json/__init__.py', 1),
    ('json.decoder', 'json/decoder.py', 0),
    ('json.encoder', 'json/encoder.py', 0),
    ('json.scanner', 'json/scanner.py', 0),
    ('re', 're/__init__.py', 1),
    ('re._compiler', 're/_compiler.py', 0),
    ('re._parser', 're/_parser.py', 0),
    ('re._constants', 're/_constants.py', 0),
    ('re._casefix', 're/_casefix.py', 0),
    ('copyreg', 'copyreg.py', 0),
    ('random', 'random.py', 0),
    ('bisect', 'bisect.py', 0),
    ('textwrap', 'textwrap.py', 0),
    ('code', 'code.py', 0),
    ('codeop', 'codeop.py', 0),
    ('operator', 'operator.py', 0),
    ('contextlib', 'contextlib.py', 0),
    ('__future__', '__future__.py', 0),
    ('token', 'token.py', 0),
    ('tokenize', 'tokenize.py', 0),
    ('heapq', 'heapq.py', 0),
]

def sym(name):
    return '_Py_M__' + name.replace('.', '_').replace('-', '_')

def main():
    entries = []
    blobs = []
    total = 0
    missing = []
    for mod, rel, ispkg in MODS:
        src = os.path.join(LIB, rel.replace('/', os.sep))
        if not os.path.exists(src):
            missing.append(rel)
            continue
        text = io.open(src, encoding='utf-8').read()
        code = compile(text, rel, 'exec')
        data = marshal.dumps(code)
        total += len(data)
        arr = ','.join(str(b) for b in data)
        blobs.append('static const unsigned char %s[] = {%s};\n' % (sym(mod), arr))
        entries.append('    {"%s", %s, (int)sizeof(%s), %d, NULL},\n' % (mod, sym(mod), sym(mod), ispkg))
    if missing:
        print('MISSING SOURCES:', missing)
    # regenerate frozen_data.h wholesale: bootstrap trio + all stdlib blobs
    BOOT = [
        ('importlib/_bootstrap.py', '_Py_M___frozen_importlib'),
        ('importlib/_bootstrap_external.py', '_Py_M___frozen_importlib_external'),
        ('zipimport.py', '_Py_M__zipimport'),
    ]
    NL = chr(10)
    dat = io.open(os.path.join(OUT, 'frozen_data.h'), 'w', newline=NL)
    dat.write('/* generated: frozen blob data (bootstrap + stdlib) */' + NL)
    for rel, symname in BOOT:
        src = os.path.join(LIB, rel.replace('/', os.sep))
        text = io.open(src, encoding='utf-8').read()
        data = marshal.dumps(compile(text, rel, 'exec'))
        arr = ','.join(str(b) for b in data)
        dat.write('static const unsigned char %s[] = {%s};' % (symname, arr) + NL)
    dat.writelines(blobs)
    dat.close()
    inc = io.open(os.path.join(OUT, 'frozen_stdlib.inc'), 'w', newline=NL)
    inc.write('/* generated: stdlib frozen table entries (%d modules) */' % len(entries) + NL)
    inc.writelines(entries)
    inc.close()
    print('frozen: %d modules, %d bytes marshalled' % (len(entries), total))

if sys.version_info[:2] != (3, 11):
    print('WARNING: host python is %s — marshal format must match 3.11!' % sys.version.split()[0])
main()
