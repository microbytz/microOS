"""build_bash.py - compile GNU bash 5.2 for Gemini OS.

Pipeline:
1. compile mkbuiltins as a HOST tool (native gcc, it is a build-time generator)
2. run it: per-def .c production + builtins.c/builtext.h table generation
3. write signames.h for the gemlibc signal set
4. compile all bash objects with the gemini gcc -m32 pipeline
5. link BASH.ELF into posix/
config.h is hand-written in bash_port/config.h (iterate on compile errors).
"""
import os, sys, glob, subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASH = os.path.join(ROOT, 'vendor', 'bash')
PORT = os.path.join(ROOT, 'bash_port')
LIBC = os.path.join(ROOT, 'libc')
BUILD = os.path.join(ROOT, 'bash_build')
GENDIR = os.path.join(BUILD, 'builtins')
os.makedirs(GENDIR, exist_ok=True)

def log(*a):
    print('[bash]', *a, flush=True)

def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)

# ---------------- 1. host mkbuiltins ----------------
def build_host_tools():
    exe = os.path.join(BUILD, 'mkbuiltins.exe')
    src = os.path.join(BASH, 'builtins', 'mkbuiltins.c')
    if os.path.exists(exe) and os.path.getmtime(exe) > os.path.getmtime(src):
        return exe
    # mkbuiltins includes config.h/bash headers but only needs trivial parts;
    # compile with host defaults plus an include path for shape/unitxed deps.
    r = run(['gcc', '-O2', '-std=gnu89', '-o', exe, src,
             '-I', PORT, '-I', BASH, '-I', os.path.join(BASH, 'include'),
             '-DNULL=0', '-w'])
    if r.returncode != 0:
        # retry with the xmalloc shim objects it may need
        log('mkbuiltins host compile failed:')
        print(r.stderr[-2000:])
        sys.exit(1)
    log('host mkbuiltins built')
    return exe

def fwd(x):
    return x.replace(chr(92), '/')

def gen_builtins(mk):
    defs = sorted(glob.glob(os.path.join(BASH, 'builtins', '*.def')))
    defs = [d for d in defs if os.path.basename(d) not in ('reserved.def',)]
    # per-def production: mkbuiltins -D dir file.def  -> file.c in cwd
    produced = []
    for d in defs:
        base = os.path.basename(d)[:-4]
        out = os.path.join(GENDIR, base + '.c')
        if os.path.exists(out) and os.path.getmtime(out) > os.path.getmtime(d):
            produced.append(out)
            continue
        r = subprocess.run([mk, '-D', fwd(os.path.join(BASH, 'builtins')), fwd(d)],
                           cwd=GENDIR, capture_output=True, text=True)
        if not os.path.exists(out):
            log('def production failed for', base, r.stderr[-400:], r.stdout[-400:])
            sys.exit(1)
        produced.append(out)
    # table generation
    bt_h = os.path.join(GENDIR, 'builtext.h')
    bt_c = os.path.join(GENDIR, 'builtins.c')
    if not (os.path.exists(bt_h) and os.path.exists(bt_c)):
        r = subprocess.run([mk, '-externfile', bt_h, '-includefile', bt_h,
                            '-structfile', bt_c, '-noproduction',
                            '-D', fwd(os.path.join(BASH, 'builtins'))] + [fwd(d) for d in defs],
                           cwd=GENDIR, capture_output=True, text=True)
        if not os.path.exists(bt_c):
            log('table gen failed:', r.stderr[-400:], r.stdout[-400:])
            sys.exit(1)
    log('builtins generated:', len(produced), 'def files')
    return produced

def gen_syntax(mk_unused=None):
    out = os.path.join(BUILD, 'syntax.c')
    if os.path.exists(out):
        return
    src = os.path.join(BASH, 'mksyntax.c')
    tool = os.path.join(BUILD, 'mksyntax.exe')
    r = run(['gcc', '-O2', '-std=gnu89', '-o', tool, src,
             '-I', PORT, '-I', BASH, '-I', os.path.join(BASH, 'include'), '-w'])
    if r.returncode != 0:
        log('mksyntax host compile failed:', r.stderr[-800:])
        sys.exit(1)
    r = subprocess.run([tool], cwd=BUILD, capture_output=True, text=True)
    # mksyntax writes y.output-free syntax.c into cwd
    if not os.path.exists(out):
        # some versions print to stdout
        if r.stdout:
            open(out, 'w', newline=chr(10)).write(r.stdout)
    if not os.path.exists(out):
        log('syntax.c generation failed')
        sys.exit(1)
    log('syntax.c generated')

def gen_signames():
    p = os.path.join(BUILD, "signames.h")
    with open(p, "w", newline="\n") as f:
        f.write("/* gemini cross-build variant */\n")
        f.write("extern char *signal_names[];\n")
        f.write("extern void initialize_signames PARAMS((void));\n")


# ---------------- compile ----------------
MINGW_INC = 'C:/mingw64/bin/../lib/gcc/x86_64-w64-mingw32/15.2.0/include'

CFLAGS = ['-m32', '-ffreestanding', '-nostdlib', '-fno-builtin',
          '-fno-stack-protector', '-fno-stack-check',
          '-mno-stack-arg-probe', '-Os', '-nostdinc',
          '-isystem', MINGW_INC,
          '-I', LIBC,
          '-I', os.path.join(PORT, 'include'),
          '-I', PORT,
          '-I', BUILD,
          '-I', GENDIR,
          '-I', BASH,
          '-I', os.path.join(BASH, 'include'),
          '-I', os.path.join(BASH, 'builtins'),
          '-I', os.path.join(BASH, 'lib'),
          '-I', os.path.join(BASH, 'lib', 'glob'),
          '-I', os.path.join(BASH, 'lib', 'tilde'),
          '-I', os.path.join(BASH, 'lib', 'readline'),
          '-I', os.path.join(BASH, 'lib', 'termcap'),
          '-I', os.path.join(BASH, 'lib', 'sh'),
          '-U_WIN32', '-U_WIN64', '-U__MINGW32__', '-U__MINGW64__', '-UMSVC',
          '-std=gnu99', '-fcommon', '-DHAVE_CONFIG_H',
          '-include', os.path.join(PORT, 'bashfirst.h'),
          '-w']

def sources():
    out = []
    # top-level
    for f in sorted(glob.glob(os.path.join(BASH, '*.c'))):
        base = os.path.basename(f)
        if base in ('mksyntax.c', 'syntax.c', 'jobs.c'):  # host tool / generated / nojobs.c used instead
            continue
        out.append(f)
    out.append(os.path.join(BUILD, 'syntax.c'))
    # builtins support + generated
    for base in ('common.c', 'evalfile.c', 'evalstring.c', 'getopt.c', 'bashgetopt.c'):
        out.append(os.path.join(BASH, 'builtins', base))
    out += sorted(glob.glob(os.path.join(GENDIR, '*.c')))
    # lib/sh portability (netopen: network redirections disabled)
    out += [f for f in sorted(glob.glob(os.path.join(BASH, 'lib', 'sh', '*.c'))) if 'netopen' not in f and 'strtoimax' not in f and 'strtoumax' not in f]
    # lib/glob + tilde
    out += [f for f in sorted(glob.glob(os.path.join(BASH, 'lib', 'glob', '*.c'))) if '_loop' not in f]  # *_loop.c are #included templates
    out += [f for f in sorted(glob.glob(os.path.join(BASH, 'lib', 'tilde', '*.c'))) if os.path.basename(f) != 'shell.c']  # shell.c is a test harness
    # readline
    rl_skip = ('vi_keymap.c', 'emacs_keymap.c')  # keep: actually include them
    rl_exclude = ('xmalloc.c', 'xfree.c', 'tilde.c', 'shell.c',
                  'emacs_keymap.c', 'vi_keymap.c')  # bash provides xmalloc/tilde/shell; keymaps are #included by keymaps.c
    out += [f for f in sorted(glob.glob(os.path.join(BASH, 'lib', 'readline', '*.c'))) if os.path.basename(f) not in rl_exclude]
    # termcap
    out += sorted(glob.glob(os.path.join(BASH, 'lib', 'termcap', '*.c')))
    out.append(os.path.join(BASH, 'support', 'signames.c'))
    return out

def objname(src):
    # unique object name from path tail
    parts = src.replace('\\', '/').split('/')
    if 'lib' in parts:
        i = parts.index('lib')
        tag = 'lib_' + parts[i + 1] + '_'
    elif 'builtins' in parts or GENDIR.replace('\\', '/') in src.replace('\\', '/'):
        tag = 'bltin_'
    else:
        tag = 'core_'
    base = os.path.basename(src)[:-2]
    return os.path.join(BUILD, tag + base + '.o')

def compile_all():
    import concurrent.futures, shutil
    shutil.rmtree(os.path.join(BUILD, 'err'), ignore_errors=True)
    srcs = sources()
    srcs.append(os.path.join(PORT, 'bashcompat.c'))
    total = len(srcs)
    portdeps = glob.glob(os.path.join(PORT, '*.h'))

    def need(src):
        obj = objname(src)
        if os.path.exists(obj) and os.path.getmtime(obj) > os.path.getmtime(src):
            if all(os.path.getmtime(obj) > os.path.getmtime(d) for d in portdeps):
                return None
        return src

    todo = [s for s in srcs if need(s)]
    log('compiling %d of %d (parallel)' % (len(todo), total))

    def work(src):
        flags = list(CFLAGS)
        if '/lib/' not in src.replace(chr(92), '/'):
            flags.append('-DSHELL')
        r = run(['gcc'] + flags + ['-c', src, '-o', objname(src)])
        return (src, r.returncode, r.stderr)

    fails = []
    done = [0]
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as ex:
        for src, rc, err in ex.map(work, todo):
            done[0] += 1
            if rc != 0:
                fails.append((src, err))
            elif done[0] % 25 == 0:
                print('  [%d/%d] ...' % (done[0], len(todo)), flush=True)
    log('compiled %d/%d, %d failed' % (total - len(fails), total, len(fails)))
    if fails:
        os.makedirs(os.path.join(BUILD, 'err'), exist_ok=True)
        for src, err in fails:
            n = os.path.basename(src)[:-2] + '.err.txt'
            open(os.path.join(BUILD, 'err', n), 'w', newline='\n').write(err)
        # summary of first error line per file
        print()
        for src, err in fails[:40]:
            first = ''
            for ln in err.splitlines():
                if 'error:' in ln:
                    first = ln.strip()
                    break
            print('FAIL %-24s %s' % (os.path.basename(src), first[:110]))
        return False
    return True

def link():
    objs = sorted(glob.glob(os.path.join(BUILD, '*.o')))
    objs = [o for o in objs if 'mkbuiltins' not in o and 'mksyntax' not in o]

    # runtime objects, same protocol as build_posix.py
    pb = os.path.join(ROOT, 'posix_build')
    os.makedirs(pb, exist_ok=True)
    crt0_o = os.path.join(pb, 'crt0.o')
    if not os.path.exists(crt0_o):
        r = run(['nasm', '-f', 'win32', os.path.join(LIBC, 'crt0.asm'), '-o', crt0_o])
        if r.returncode != 0:
            log('crt0 nasm failed:', r.stderr[-400:])
            return False
    setjmp_o = os.path.join(pb, 'setjmp.o')
    if not os.path.exists(setjmp_o):
        r = run(['nasm', '-f', 'win32', os.path.join(LIBC, 'setjmp.asm'), '-o', setjmp_o])
        if r.returncode != 0:
            log('setjmp nasm failed:', r.stderr[-400:])
            return False
    libc_o = os.path.join(pb, 'libc.o')
    libc_c = os.path.join(LIBC, 'libc.c')
    if (not os.path.exists(libc_o)) or os.path.getmtime(libc_o) < os.path.getmtime(libc_c):
        r = run(['gcc', '-m32', '-ffreestanding', '-nostdlib', '-fno-builtin',
                 '-fno-stack-protector', '-fno-stack-check', '-mno-stack-arg-probe',
                 '-Os', '-nostdinc', '-isystem', MINGW_INC, '-I', LIBC,
                 '-U_WIN32', '-U_WIN64', '-U__MINGW32__', '-U__MINGW64__',
                 '-std=gnu99', '-w', '-c', libc_c, '-o', libc_o])
        if r.returncode != 0:
            log('libc compile failed:', r.stderr[-800:])
            return False

    ldscript = os.path.join(ROOT, 'tools', 'posix.ld')
    pe = os.path.join(BUILD, 'bash.tmp.exe')
    out = os.path.join(ROOT, 'posix', 'BASH.ELF')

    libobjs = [o for o in objs if os.path.basename(o).startswith('lib_')]
    coreobjs = [o for o in objs if not os.path.basename(o).startswith('lib_')]
    liba = os.path.join(BUILD, 'libbash.a')
    if os.path.exists(liba):
        os.remove(liba)
    resp = os.path.join(BUILD, 'libobjs.rsp')
    with open(resp, 'w', newline='\n') as f:
        f.write('\n'.join('\"%s\"' % o.replace(chr(92), '/') for o in libobjs))
    r = subprocess.run(['ar', 'rcs', liba, '@' + resp], capture_output=True, text=True)
    if r.returncode != 0:
        log('ar failed:', r.stderr[-400:])
        return False

    resp2 = os.path.join(BUILD, 'objs.rsp')
    with open(resp2, 'w', newline='\n') as f:
        f.write('\n'.join('\"%s\"' % o.replace(chr(92), '/') for o in coreobjs))

    r = subprocess.run(['ld', '-m', 'i386pe', '--image-base', '0', '-T', ldscript,
                        crt0_o, '@' + resp2, libc_o, setjmp_o, liba, '-o', pe],
                       capture_output=True, text=True)
    if r.returncode != 0:
        log('link failed:')
        und = sorted(set(ln.strip() for ln in r.stderr.splitlines() if 'undefined' in ln.lower()))
        seen = set()
        for ln in und:
            key = ln.split('`')[-1][:60] if '`' in ln else ln[:60]
            if key in seen:
                continue
            seen.add(key)
            print(ln[:140])
        print('total undefined-ref lines:', len(und))
        return False
    r = run(['objcopy', '-O', 'elf32-i386', pe, out])
    if r.returncode != 0:
        log('objcopy failed:', r.stderr[-400:])
        return False
    d = open(out, 'rb').read(4)
    assert d == b'\x7fELF', 'not an ELF'
    log('linked', out, os.path.getsize(out), 'bytes')
    return True

if __name__ == '__main__':
    gen_signames()
    gen_syntax()
    mk = build_host_tools()
    gen_builtins(mk)
    if compile_all():
        link()
