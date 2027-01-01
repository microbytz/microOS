"""build_php.py - compile PHP 8.4 Zend engine for Gemini OS.

Strategy mirrors build_python.py: compile Zend/TSRM/main/streams/embed/ext
subset with the gemini gcc -m32 pipeline into php_build/*.o, archive
php.a, link posix/PHP.ELF via ld -mi386pe + objcopy.

php_config.h / zend_config.h / build-defs.h / internal_functions.c are
hand-generated or script-generated stand-ins for autoconf output.
"""
import os, sys, glob, subprocess, time, re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PHP = os.path.join(ROOT, 'vendor', 'php-8.4.28')
BUILD = os.path.join(ROOT, 'php_build')
PORT = os.path.join(ROOT, 'php_port')
LIBC = os.path.join(ROOT, 'libc')
os.makedirs(BUILD, exist_ok=True)

# ------------------------------------------------------------------
# extension set (dependency order: deps before dependents)
# ------------------------------------------------------------------
EXTS = ['pcre', 'standard', 'json', 'hash', 'random', 'reflection',
        'date', 'ctype', 'filter', 'spl', 'gemini']

# ------------------------------------------------------------------
# generate main/internal_functions.c from internal_functions.c.in
# ------------------------------------------------------------------

def gen_internal_functions():
    """Replicates build/genif.sh: phpext_*_ptr entries in dep order,
    includes for headers mentioning phpext_."""
    deps = {
        'spl': ['pcre', 'standard', 'json'],
        'filter': ['pcre'],
    }
    # topo sort: deps first
    order = []
    seen = set()
    def visit(m):
        if m in seen:
            return
        for d in deps.get(m, []):
            visit(d)
        seen.add(m)
        order.append(m)
    for m in EXTS:
        visit(m)

    includes = []
    for m in EXTS:
        for h in sorted(glob.glob(os.path.join(PHP, 'ext', m, '*.h'))):
            try:
                txt = open(h, encoding='utf-8', errors='replace').read()
            except OSError:
                continue
            if 'phpext_' in txt:
                rel = os.path.relpath(h, PHP).replace('\\', '/')
                includes.append('#include "%s"' % rel)

    ptrs = '\n'.join('\tphpext_%s_ptr,@NEWLINE@' % m for m in order)
    inc = '\n'.join(includes)

    tpl = open(os.path.join(PHP, 'main', 'internal_functions.c.in'),
               encoding='utf-8').read()
    out = (tpl
           .replace('@EXT_INCLUDE_CODE@', inc)
           .replace('@EXT_MODULE_PTRS@', ptrs)
           .replace('@NEWLINE@', '\n'))
    dst = os.path.join(PHP, 'main', 'internal_functions.c')
    if not os.path.exists(dst) or open(dst, encoding='utf-8').read() != out:
        open(dst, 'w', encoding='utf-8', newline='\n').write(out)
    print('internal_functions.c: %d modules %s' % (len(order), order))

gen_internal_functions()

# ------------------------------------------------------------------
# source lists
# ------------------------------------------------------------------

def zend_sources():
    excl = ('zend_dtrace.c',)   # dtrace probes; guarded but skip anyway
    out = []
    for f in sorted(glob.glob(os.path.join(PHP, 'Zend', '*.c'))):
        if os.path.basename(f) in excl:
            continue
        out.append(f)
    # Zend/Optimizer subdir (zend.c calls zend_optimizer_startup unconditionally)
    for f in sorted(glob.glob(os.path.join(PHP, 'Zend', 'Optimizer', '*.c'))):
        if os.path.basename(f) == 'ssa_integrity.c':
            continue   # include-only TU pulled in by dfa_pass.c under ZEND_DEBUG
        out.append(f)
    return out

def tsrm_sources():
    return [os.path.join(PHP, 'TSRM', 'TSRM.c')]

def main_sources():
    excl = ('fastcgi.c', 'debug_gdb_scripts.c')  # CGI SAPI; gdb helper (.pushsection)
    out = []
    for f in sorted(glob.glob(os.path.join(PHP, 'main', '*.c'))):
        if os.path.basename(f) in excl:
            continue
        out.append(f)
    out += sorted(glob.glob(os.path.join(PHP, 'main', 'streams', '*.c')))
    return out

def sapi_sources():
    return [os.path.join(PHP, 'sapi', 'embed', 'php_embed.c')]

def pcre_sources():
    # exact bundled list from ext/pcre/config0.m4 (JIT disabled -> no sljit)
    names = """pcre2_auto_possess.c pcre2_chartables.c pcre2_chkdint.c
    pcre2_compile.c pcre2_config.c pcre2_context.c pcre2_convert.c
    pcre2_dfa_match.c pcre2_error.c pcre2_extuni.c pcre2_find_bracket.c
    pcre2_jit_compile.c pcre2_maketables.c pcre2_match_data.c
    pcre2_match.c pcre2_newline.c pcre2_ord2utf.c pcre2_pattern_info.c
    pcre2_script_run.c pcre2_serialize.c pcre2_string_utils.c
    pcre2_study.c pcre2_substitute.c pcre2_substring.c pcre2_tables.c
    pcre2_ucd.c pcre2_valid_utf.c pcre2_xclass.c""".split()
    out = [os.path.join(PHP, 'ext', 'pcre', 'pcre2lib', n) for n in names]
    out.append(os.path.join(PHP, 'ext', 'pcre', 'php_pcre.c'))
    return out

def ext_sources(ext):
    if ext == 'pcre':
        return pcre_sources()
    out = []
    for f in sorted(glob.glob(os.path.join(PHP, 'ext', ext, '*.c'))):
        base = os.path.basename(f)
        if base == 'dns_win32.c':
            continue
        out.append(f)
    # subdirectory sources (date/lib, hash subdirs, standard/libavifinfo)
    for f in sorted(glob.glob(os.path.join(PHP, 'ext', ext, '*', '*.c'))):
        if '/tests/' in f.replace('\\', '/'):
            continue
        out.append(f)
    for f in sorted(glob.glob(os.path.join(PHP, 'ext', ext, '*', '*', '*.c'))):
        if '/tests/' in f.replace('\\', '/'):
            continue
        rel = f.replace('\\', '/')
        # 32-bit Keccak: only generic32lc per ext/hash/config.m4
        if ext == 'hash' and 'generic64lc' in rel:
            continue
        out.append(f)
    return out

# ------------------------------------------------------------------
# compile
# ------------------------------------------------------------------

GCCINC = 'C:/mingw64/bin/../lib/gcc/x86_64-w64-mingw32/15.2.0/include'

BASE_CFLAGS = ['-m32', '-ffreestanding', '-nostdlib', '-fno-builtin',
               '-fno-stack-protector', '-fno-stack-check',
               '-mno-stack-arg-probe', '-Os', '-nostdinc',
               '-isystem', GCCINC,
               '-I' + LIBC,
               '-I' + PHP,                # for "ext/..." includes
               '-I' + os.path.join(PHP, 'main'),
               '-I' + os.path.join(PHP, 'main', 'streams'),
               '-I' + os.path.join(PHP, 'Zend'),
               '-I' + os.path.join(PHP, 'TSRM'),
               '-I' + os.path.join(PHP, 'sapi', 'embed'),
               '-I' + PORT,
               '-U_WIN32', '-U_WIN64', '-U__MINGW32__', '-U__MINGW64__',
               '-UMSVC', '-U_REENTRANT',
               '-w']

# per-extension include dirs (bare "php_xxx.h" style includes)
for e in EXTS:
    BASE_CFLAGS += ['-I' + os.path.join(PHP, 'ext', e)]
# pcre2lib internal headers
BASE_CFLAGS += ['-I' + os.path.join(PHP, 'ext', 'pcre', 'pcre2lib')]
# date timelib
BASE_CFLAGS += ['-I' + os.path.join(PHP, 'ext', 'date', 'lib')]

def flags_for(src):
    flags = list(BASE_CFLAGS)
    rel = os.path.relpath(src, PHP).replace('\\', '/')
    if rel.startswith('ext/pcre/pcre2lib/'):
        flags += ['-DHAVE_CONFIG_H']
    if 'ext/hash/sha3/generic32lc/' in rel or rel == 'ext/hash/hash_sha3.c':
        flags += ['-I' + os.path.join(PHP, 'ext', 'hash', 'sha3', 'generic32lc'),
                  '-DKeccakP200_excluded', '-DKeccakP400_excluded',
                  '-DKeccakP800_excluded', '-DZEND_ENABLE_STATIC_TSRMLS_CACHE=1']
    return flags

# header deps: any libc/vendor header change forces rebuild of everything
HDRS = ([os.path.join(PHP, 'main', 'php_config.h'),
         os.path.join(PHP, 'Zend', 'zend_config.h')] +
        glob.glob(os.path.join(LIBC, '*.h')) +
        glob.glob(os.path.join(LIBC, 'sys', '*.h')) +
        glob.glob(os.path.join(LIBC, 'netinet', '*.h')) +
        glob.glob(os.path.join(LIBC, 'arpa', '*.h')) +
        glob.glob(os.path.join(PORT, '*.h')) +
        glob.glob(os.path.join(ROOT, 'sdk', 'include', 'gemini', '*.h')))
HDR_MT = {}
HDR_MAX = [0.0]
def hdr_newest():
    newest = HDR_MAX[0]
    for h in HDRS:
        try:
            m = os.path.getmtime(h)
        except OSError:
            continue
        if m != HDR_MT.get(h):
            HDR_MT[h] = m
            if m > newest:
                newest = m
    HDR_MAX[0] = newest
    return newest

def compile_one(src):
    rel = os.path.relpath(src, PHP).replace('\\', '_').replace('/', '_')
    if src.startswith(PORT):
        rel = 'port_' + os.path.basename(src)[:-2]
    obj = os.path.join(BUILD, rel + '.o')
    newest = max(os.path.getmtime(src), hdr_newest())
    if os.path.exists(obj) and os.path.getmtime(obj) > newest:
        return obj, None
    cmd = ['gcc'] + flags_for(src) + ['-c', src, '-o', obj]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        return obj, (src, r.stderr)
    return obj, None

def main():
    srcs = (zend_sources() + tsrm_sources() + main_sources() +
            sapi_sources() +
            [f for e in EXTS for f in ext_sources(e)] +
            [os.path.join(PORT, 'phpcompat.c'),
             os.path.join(PORT, 'phpmain.c')])
    # de-dup
    seen = set()
    srcs = [s for s in srcs if not (s in seen or seen.add(s))]
    print(f'compiling {len(srcs)} files')
    # drop stale objects whose sources are no longer in the build
    want = set()
    for s in srcs:
        rel = os.path.relpath(s, PHP).replace('\\', '_').replace('/', '_')
        if s.startswith(PORT):
            rel = 'port_' + os.path.basename(s)[:-2]
        want.add(os.path.join(BUILD, rel + '.o'))
    for o in glob.glob(os.path.join(BUILD, '*.o')):
        if o not in want:
            os.unlink(o)
    objs = []
    fails = []
    t0 = time.time()
    from concurrent.futures import ThreadPoolExecutor
    results = list(ThreadPoolExecutor(max_workers=8).map(compile_one, srcs))
    for obj, err in results:
        if err:
            fails.append(err)
        else:
            objs.append(obj)
    print(f'compiled {len(objs)} ok, {len(fails)} failed in {time.time()-t0:.1f}s')
    show = int(os.environ.get('SHOW', '8'))
    for src, errtext in fails[:show]:
        lines = [l for l in errtext.splitlines() if 'error' in l.lower()]
        print('===', os.path.relpath(src, PHP))
        for l in lines[:8]:
            print('   ', l.strip()[:170])
    if fails:
        names = ' '.join(sorted(set(os.path.basename(f[0]) for f in fails)))
        print('FAILED FILES:', names)
    if fails:
        sys.exit(1)

    # ---- link ----
    ar = os.path.join(BUILD, 'php.a')
    all_objs = sorted(glob.glob(os.path.join(BUILD, '*.o')))
    if os.path.exists(ar):
        os.unlink(ar)
    r = subprocess.run(['ar', 'rcs', ar] + all_objs, capture_output=True, text=True)
    if r.returncode:
        print('ar failed:', r.stderr[:500]); sys.exit(2)

    # support objects: gemlibc + crt0 + setjmp (same as build_python)
    libc_c = os.path.join(LIBC, 'libc.c')
    libc_o = os.path.join(BUILD, 'gemlibc.o')
    r = subprocess.run(['gcc', '-m32', '-ffreestanding', '-nostdlib',
                        '-fno-builtin', '-fno-stack-protector',
                        '-mno-stack-arg-probe', '-Os', '-nostdinc',
                        '-I' + LIBC, '-isystem', GCCINC,
                        '-w', '-c', libc_c, '-o', libc_o],
                       capture_output=True, text=True)
    if r.returncode:
        print('libc compile failed:'); print(r.stderr[:1500]); sys.exit(2)
    setjmp_o = os.path.join(BUILD, 'setjmp.o')
    subprocess.run(['nasm', '-f', 'win32',
                    os.path.join(LIBC, 'setjmp.asm'), '-o', setjmp_o],
                   capture_output=True)
    crt0_o = os.path.join(BUILD, 'crt0.o')
    subprocess.run(['nasm', '-f', 'win32',
                    os.path.join(LIBC, 'crt0.asm'), '-o', crt0_o],
                   capture_output=True)

    # SDK TrueType renderer backing the gemini extension scalable-text
    # functions. Compiled with the same freestanding mini-libc headers.
    truetype_o = os.path.join(BUILD, 'gemttf.o')
    r = subprocess.run(['gcc', '-m32', '-ffreestanding', '-nostdlib',
                        '-fno-builtin', '-fno-stack-protector',
                        '-mno-stack-arg-probe', '-Os', '-nostdinc',
                        '-I' + LIBC, '-isystem', GCCINC,
                        '-I' + os.path.join(ROOT, 'sdk', 'include'),
                        '-w', '-c', os.path.join(ROOT, 'sdk', 'truetype.c'),
                        '-o', truetype_o],
                       capture_output=True, text=True)
    if r.returncode:
        print('truetype compile failed:'); print(r.stderr[:1500]); sys.exit(2)

    # fiber context-switch asm (boost i386 sysv, adapted to i386pe COFF)
    fiber_objs = build_fiber_objects()

    pe = os.path.join(BUILD, 'php.tmp.exe')
    cmd = ['ld', '-m', 'i386pe', '--image-base', '0', '-T',
           os.path.join(ROOT, 'tools', 'posix.ld'),
           crt0_o, libc_o, setjmp_o, truetype_o] + fiber_objs + \
          ['--start-group', ar, '--end-group', '-o', pe]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        print('LINK FAILED:')
        print(r.stderr[:8000])
        sys.exit(2)
    elf = os.path.join(ROOT, 'posix', 'PHP.ELF')
    r = subprocess.run(['objcopy', '--strip-all', '-O', 'elf32-i386', pe, elf],
                       capture_output=True, text=True)
    if r.returncode:
        print('objcopy failed:', r.stderr[:500]); sys.exit(2)
    print('PHP.ELF linked:', os.path.getsize(elf), 'bytes')

def build_fiber_objects():
    """Assemble Zend/asm i386 fiber context switch for i386pe COFF.
    The upstream files are ELF-gas SysV; we copy them to php_build with
    '_' symbol prefixes for the COFF C convention and assemble with gcc."""
    objs = []
    # php_port/asm holds COFF-sanitized copies (ELF .type/.size/.section
    # directives stripped — mingw `as` rejects them).
    asm_dir = os.path.join(PORT, 'asm')
    for name in ('make_i386_sysv_elf_gas.S', 'jump_i386_sysv_elf_gas.S'):
        src = os.path.join(asm_dir, name)
        if not os.path.exists(src):
            continue
        # read, add underscore to C-callable symbols
        txt = open(src, encoding='utf-8', errors='replace').read()
        # symbols used by zend_fibers.c: make_fcontext, jump_fcontext
        for sym in ('make_fcontext', 'jump_fcontext', 'transfer_fcontext'):
            txt = re.sub(r'\b%s\b' % sym, '_' + sym, txt)
        work = os.path.join(BUILD, name.replace('.S', '.S'))
        open(work, 'w', encoding='utf-8', newline='\n').write(txt)
        obj = os.path.join(BUILD, name.replace('.S', '.o'))
        r = subprocess.run(['gcc', '-m32', '-c', work, '-o', obj],
                           capture_output=True, text=True)
        if r.returncode != 0:
            print('fiber asm failed for', name)
            print(r.stderr[:2000])
            sys.exit(2)
        objs.append(obj)
    return objs

if __name__ == '__main__':
    main()
