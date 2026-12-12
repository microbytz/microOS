import io

# --- Makefile ---
p = 'vendor/micropython-1.24.1/ports/gemini/Makefile'
lines = io.open(p, encoding='utf-8', errors='replace').read().split('\n')
out = []
tab = chr(9)
for ln in lines:
    out.append(ln)
    if ln == 'INC += -I$(LIBC)':
        out.append('INC += -I$(ROOT)/posix')
    if ln.rstrip() == tab + 'main.c ' + chr(92):
        out.append(tab + 'modgemini.c ' + chr(92))
    if ln.startswith('SRC_QSTR += main.c ') and 'modgemini' not in ln:
        out[-1] = ln.replace('main.c ', 'main.c modgemini.c ', 1)
io.open(p, 'w', encoding='utf-8', newline='').write('\n'.join(out))
print('Makefile:')
print('\n'.join(out[21:42]))

# --- main.c heap fix ---
p = 'vendor/micropython-1.24.1/ports/gemini/main.c'
s = io.open(p, encoding='utf-8', errors='replace').read()
old = 'static char *stack_top;\nstatic char heap[MICROPY_HEAP_SIZE];\n'
new = ('static char *stack_top;\n'
       '// Heap is malloc\'ed at runtime: a static array this size would be\n'
       '// loaded as part of the ELF image for no benefit.\n'
       'static char *heap;\n')
assert old in s, 'heap decl not found'
s = s.replace(old, new, 1)
old = '    gc_init(heap, heap + sizeof(heap));'
new = ('    heap = malloc(MICROPY_HEAP_SIZE);\n'
       '    if (!heap) {\n'
       '        mp_hal_stdout_tx_strn("MPY: no heap\\n", 13);\n'
       '        return 1;\n'
       '    }\n'
       '    gc_init(heap, heap + MICROPY_HEAP_SIZE);')
assert old in s, 'gc_init not found'
s = s.replace(old, new, 1)
if '#include <stdlib.h>' not in s:
    s = s.replace('#include <string.h>', '#include <string.h>\n#include <stdlib.h>', 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('main.c ok')
