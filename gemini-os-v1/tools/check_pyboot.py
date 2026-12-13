"""Check serial_drive.log for CPython boot-test markers."""
import io, os, sys, time

LOG = 'serial.log'
MARKERS = [
    'PYTHON: cpython boot test',
    'PYTHON: version ok',
    'PYTHON: genexp ok',
    'PYTHON: exception ok',
    'PYTHON: dict ok',
    'PYTHON: class ok',
    'PYTHON: math ok',
    'PYTHON: str ok',
    'PYTHON: done',
]
deadline = time.time() + 420
seen = set()
while time.time() < deadline:
    if os.path.exists(LOG):
        try:
            data = io.open(LOG, encoding='utf-8', errors='replace').read()
        except OSError:
            data = ''
        for m in MARKERS:
            if m in data:
                if m not in seen:
                    print('PASS', m, flush=True)
                seen.add(m)
        if 'python init failed' in data and 'INITFAIL' not in seen:
            print('INITFAIL marker in log', flush=True)
            seen.add('INITFAIL')
        if len(seen) >= len(MARKERS):
            print('ALL PYTHON MARKERS PASS', flush=True)
            sys.exit(0)
    time.sleep(5)
print('TIMEOUT. missing:', [m for m in MARKERS if m not in seen], flush=True)
# dump python-ish context lines
if os.path.exists(LOG):
    data = io.open(LOG, encoding='utf-8', errors='replace').read()
    for ln in data.splitlines():
        if 'ython' in ln.lower() or 'PYTHON' in ln:
            print('LOG>', ln[:140])
sys.exit(1)
