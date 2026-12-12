import io, sys
try:
    s = io.open('serial_drive.log', encoding='utf-8', errors='replace').read()
except OSError:
    print('no serial log yet'); sys.exit(2)
markers = [
    # Part 1: host-compiled TypeScript graphics demo
    'tsgfx: window created', 'tsgfx: rects drawn', 'tsgfx: pixels drawn',
    'tsgfx: text drawn', 'tsgfx: beep done', 'tsgfx: done',
    # Part 2: on-device compile pipeline
    'tscomp: stripped', 'tscomp: writefile ok true',
    'tsdemo: vec 34', 'tsdemo: arrow 42', 'tsdemo: class 106',
    'tsdemo: enum 1 Right', 'tsdemo: done', 'tscomp: done',
]
missing = [m for m in markers if m not in s]
for m in markers:
    print(('PASS ' if m in s else 'MISS ') + m)
# failure signals
for bad in ('tscomp: FAIL', 'InternalError', 'tsgfx: FAIL'):
    if bad in s:
        print('BAD-SIGNAL: ' + bad)
sys.exit(1 if missing else 0)
