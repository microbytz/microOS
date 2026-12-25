#!/usr/bin/env python3
"""Check the flat kernel and embedded application snapshot."""
from pathlib import Path
import struct
kernel = Path('kernel.bin').read_bytes()
for marker in (b'Kernel initialization complete!', b'DESKTOP.CFG'):
    if marker not in kernel:
        raise SystemExit('Missing kernel data: ' + repr(marker))
obj = Path('apps_snapshot_blob.o').read_bytes()
size, offset = struct.unpack_from('<II', obj, 36)
blob = obj[offset:offset+size]
if not blob or len(blob) != size or blob not in kernel:
    raise SystemExit('Embedded application snapshot was not preserved')
print('Kernel data and application snapshot verified')
