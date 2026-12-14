import io, re

def patch(path, fn):
    s = io.open(path, encoding='utf-8').read()
    io.open(path, 'w', encoding='utf-8', newline='\n').write(fn(s))

# 1. termios.h — comprehensive posix bit set, round 2
def termios_fix(s):
    if 'ECHOK' in s:
        return s
    add = '''
/* round-2 additions: remaining posix bits used by bash/readline */
#define CS5   0000000
#define CS6   0000020
#define CS7   0000040
#define CSIZE 0000060
#define CSTOPB 0000100
#define PARENB 0000400
#define PARODD 0001000
#define ECHOK  0000040
#define ECHOCTL 0001000
#define ECHOKE 0004000
#define IEXTEN 0100000
#define TOSTOP 0000400
#define NOFLSH 0000200
#define PENDIN 0040000
#define TCOOFF 0
#define TCOON  1
#define TCIOFF 2
#define TCION  3
int tcflow(int fd, int action);
'''
    idx = s.find('int tcgetattr(int fd, struct termios* t);')
    return s[:idx] + add + s[idx:]
patch('libc/termios.h', termios_fix)

# 2. bashcompat.c — utime sig, sigaction impl rewrite, gethostname
def compat_fix(s):
    # utime: correct struct type
    s = s.replace('int utime(const char* path, const void* times) {',
                  'int utime(const char* path, const struct utimbuf* times) {')
    # rewrite bash_posix_sigaction with the real struct types
    start = s.find('int bash_posix_sigaction(int sig, const void* actv, void* oldactv) {')
    if start > 0:
        # find matching close: scan braces
        depth = 0
        i = s.find('{', start)
        j = i
        while True:
            if s[j] == '{':
                depth += 1
            elif s[j] == '}':
                depth -= 1
                if depth == 0:
                    break
            j += 1
        newfn = ('int bash_posix_sigaction(int sig, const struct bash_posix_sigaction* act, struct bash_posix_sigaction* old) {\n'
                 '    void* oldh = 0;\n'
                 '    int rc;\n'
                 '    if (!act) {\n'
                 '        if (old) { old->sa_handler = 0; old->sa_mask = 0; old->sa_flags = 0; }\n'
                 '        return 0;\n'
                 '    }\n'
                 '    rc = sigaction(sig, (void*)act->sa_handler, &oldh);\n'
                 '    if (old) {\n'
                 '        old->sa_handler = (void (*)(int))oldh;\n'
                 '        old->sa_mask = 0;\n'
                 '        old->sa_flags = 0;\n'
                 '    }\n'
                 '    return rc;\n'
                 '}')
        s = s[:start] + newfn + s[j + 1:]
    if 'gethostname' not in s:
        s += '''
int gethostname(char* name, size_t len) {
    const char* h = "gemini";
    size_t n = strlen(h);
    if (n >= len) n = len - 1;
    memcpy(name, h, n);
    name[n] = 0;
    return 0;
}
'''
    return s
patch('bash_port/bashcompat.c', compat_fix)

# 3. bashfirst.h — select/gethostname protos + sys/select include if present
def first_fix(s):
    if 'gethostname' in s:
        return s
    add = '''
#include <sys/select.h>
int gethostname(char*, size_t);
/* select comes from sys/select.h */
int tcflow(int, int);

#endif
'''
    idx = s.rfind('#endif')
    return s[:idx].rstrip() + '\n' + add
patch('bash_port/bashfirst.h', first_fix)
print('final4 fixes applied')
