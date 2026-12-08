#!/usr/bin/env python3
"""Generate a lean apps_snapshot.c embedding only the solitaire-validation
payload (WINEBOX.ELF + SOL.EXE + CARDS.DLL). The full snapshot is 23MB of
posix/ apps and makes BIOS sector-loading dominate boot time; the lean one
cuts kernel.bin from 26MB to ~4.4MB for fast TCG iteration."""
import os

def c_array(name, data):
    out = [f'static const uint8_t {name}[] = {{']
    for i in range(0, len(data), 16):
        out.append('    ' + ','.join(f'0x{b:02X}' for b in data[i:i + 16]) + ',')
    out.append('};')
    return '\n'.join(out)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)
KEEP = ['WINEBOX.ELF', 'SOL.EXE', 'CARDS.DLL']
arrays, injects = [], []
for i, fname in enumerate(KEEP):
    data = open(os.path.join('posix', fname), 'rb').read()
    sym = f'app_file_{i}'
    arrays.append(c_array(sym, data))
    injects.append(f'    inject(apps_dir, "{fname}", {sym}, sizeof({sym}));')

src = f'''// AUTO-GENERATED lean solitaire-validation snapshot -- do not edit.
#include "fs.h"
#include "util.h"

{chr(10).join(arrays)}

static void inject(fs_node_t* dir, const char* name, const uint8_t* data, uint32_t size) {{
    fs_inject_file(dir, name, data, size);
}}

void apps_restore_snapshot(void) {{
    fs_node_t* root = fs_get_root();
    if (!root) return;
    fs_node_t* apps_dir = fs_find_child(root, "APPS");
    if (!apps_dir) apps_dir = fs_create_dir(root, "APPS");
    if (!apps_dir) return;
{chr(10).join(injects)}
}}
'''
open('apps_snapshot.c', 'w').write(src)
print('[lean] apps_snapshot.c with', len(KEEP), 'files')
