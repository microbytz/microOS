#!/usr/bin/env python3
"""Build tools/repo/ — the host-side Gemini OS package repo.

Layout served to the OS over http://10.0.2.2:8000 (QEMU user-net NAT):
    INDEX           "name file description" lines ('#' = comment)
    <NAME>.ELF      single-file installs (validated as .GEXE on receipt)
    <NAME>.GPK      USTAR packages unpacked into /APPS

Run:  python tools/make_repo.py
Then: cd tools/repo && python -m http.server 8000
"""
import io
import os
import tarfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = os.path.join(ROOT, 'tools', 'repo')
POSIX = os.path.join(ROOT, 'posix')

PKGDATA = b'pkg-data-ok: installed from PKGDEMO.GPK\n'
DEMO_LUA = (
    'print("lua on gemini os")\\n'
    'local t = {} for i = 1, 5 do t[i] = i * i end\\n'
    'print("squares:", table.concat(t, ","))\\n'
)
DEMO_JS = (
    'print("quickjs on gemini os");\\n'
    'let s = 0; for (let i = 1; i <= 10; i++) s += i;\\n'
    'print("sum 1..10 =", s);\\n'
)

# name -> (file_in_repo, kind, description, members)
# kind 'copy' = ship the posix file as-is (single-file install)
# kind 'gpk'  = build a tar of the listed (source, arcname) members
PKGS = [
    ('pkgdemo',   'PKGDEMO.GPK', 'gpk',  'demo package: hello app + data file',
     [('HELLO.ELF', 'PKGDEMO.ELF'), (None, 'PKGDATA.TXT')]),
    ('task',      'TASK.ELF',    'copy', 'taskwarrior clone'),
    ('sqlite',    'SQLITE.ELF',  'copy', 'sqlite3 shell — real db engine'),
    ('qjs',       'QJS.GPK',     'gpk',  'quickjs + demo script',
     [('QJS.ELF', 'QJS.ELF'), (None, 'DEMO.JS')]),
    ('lua',       'LUA.GPK',     'gpk',  'lua + demo script',
     [('LUA.ELF', 'LUA.ELF'), (None, 'DEMO.LUA')]),
    ('mpy',       'MPY.GPK',     'gpk',  'micropython + demo script',
     [('MPY.ELF', 'MPY.ELF'), ('DEMO.PY', 'DEMO.PY')]),
    ('basic',     'BASIC.GPK',   'gpk',  'gemini basic + demo program',
     [('BASIC.ELF', 'BASIC.ELF'), ('DEMO.BAS', 'DEMO.BAS')]),
    ('zmachine',  'ZPKG.GPK',    'gpk',  'z-machine + demo story',
     [('ZM.ELF', 'ZM.ELF'), ('GAME.Z3', 'GAME.Z3')]),
    ('jvm',       'JVM.GPK',     'gpk',  'uJ JVM + java/kotlin packs',
     [('JVM.ELF', 'JVM.ELF'), ('JAVA.PAK', 'JAVA.PAK'),
      ('KOTLIN.PAK', 'KOTLIN.PAK')]),
    ('tools',     'TOOLS.GPK',   'gpk',  'hexdump + base64 utils',
     [('pub/HEXDUMP.ELF', 'HEXDUMP.ELF'), ('pub/BASE64.ELF', 'BASE64.ELF')]),
    ('game2048',  'G2048.GPK',   'gpk',  '2048 console game',
     [('pub/G2048.ELF', 'G2048.ELF')]),
    ('coreutils', 'COREUTILS.GPK', 'gpk', 'grep wc head tail sort uniq tar more',
     [('pub/GREP.ELF', 'GREP.ELF'), ('pub/WC.ELF', 'WC.ELF'),
      ('pub/HEAD.ELF', 'HEAD.ELF'), ('pub/TAIL.ELF', 'TAIL.ELF'),
      ('pub/SORT.ELF', 'SORT.ELF'), ('pub/UNIQ.ELF', 'UNIQ.ELF'),
      ('pub/TAR.ELF', 'TAR.ELF'), ('pub/MORE.ELF', 'MORE.ELF')]),
    ('ed',        'ED.GPK',      'gpk',  'classic unix line editor',
     [('pub/ED.ELF', 'ED.ELF')]),
    ('gsh',       'GSH.ELF',     'copy', 'gemini shell — pipelines/jobs'),
    ('dna',       'DNA.ELF',     'copy', '.NET cil runtime'),
    ('wasm',      'WASM.ELF',    'copy', 'wasm3 runtime'),
    ('dosbox',    'DOSBOX.ELF',  'copy', 'x86 pc emulator'),
    ('winebox',   'WINEBOX.ELF', 'copy', 'win32 pe loader'),
]

# Inline payloads for tar members with no on-disk source.
SYNTH = {
    'PKGDATA.TXT': PKGDATA,
    'DEMO.LUA': DEMO_LUA.encode(),
    'DEMO.JS': DEMO_JS.encode(),
}


def main():
    os.makedirs(REPO, exist_ok=True)
    # NOTE: stale repo files are left in place — the HTTP server may hold
    # them open. Overwrite in place instead of deleting.

    index = ['# Gemini OS package index — "<name> <file> <description>"']
    skipped = []
    for entry in PKGS:
        name, arc, kind, desc = entry[0], entry[1], entry[2], entry[3]
        members = entry[4] if len(entry) > 4 else []
        if kind == 'copy':
            src = os.path.join(POSIX, arc)
            if not os.path.exists(src):
                skipped.append(name)
                continue
            with open(src, 'rb') as f, open(os.path.join(REPO, arc), 'wb') as g:
                g.write(f.read())
        else:
            missing = [s for s, a in members
                       if s and not os.path.exists(os.path.join(POSIX, s))]
            if missing:
                skipped.append('%s (%s)' % (name, ','.join(missing)))
                continue
            with tarfile.open(os.path.join(REPO, arc), 'w',
                              format=tarfile.USTAR_FORMAT) as tf:
                for src_name, member in members:
                    if src_name:
                        tf.add(os.path.join(POSIX, src_name), arcname=member)
                    else:
                        data = SYNTH[member]
                        ti = tarfile.TarInfo(member)
                        ti.size = len(data)
                        ti.mode = 0o644
                        tf.addfile(ti, io.BytesIO(data))
        index.append('%s %s %s' % (name, arc, desc))

    # NETINSTALL's fixed-URL boot test still fetches TASK.ELF directly.
    index.append('# direct-url installs: install http://host/<file>.ELF')

    with open(os.path.join(REPO, 'INDEX'), 'w', newline='\n') as f:
        f.write('\n'.join(index) + '\n')

    print('repo ->', REPO)
    for n in sorted(os.listdir(REPO)):
        print('  %12s %d' % (n, os.path.getsize(os.path.join(REPO, n))))
    if skipped:
        print('skipped (missing sources):', ', '.join(skipped))


if __name__ == '__main__':
    main()
