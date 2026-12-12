"""Measure mouse scaling: clamp to corner, then move and locate the cursor
by screenshot diff. Reports endpoint x."""
import sys, os, time, socket
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_drive as qd

_sock = None
def persistent_mon(cmd, wait=0.12):
    global _sock
    for attempt in range(4):
        try:
            if _sock is None:
                _sock = socket.create_connection(qd.MON, 5)
                _sock.settimeout(0.3)
                time.sleep(0.2)
            _sock.sendall((cmd + '\n').encode())
            if wait:
                time.sleep(wait)
                try:
                    while _sock.recv(65536): break
                except socket.timeout: pass
            return
        except OSError:
            try: _sock.close()
            except Exception: pass
            _sock = None
            time.sleep(0.5)
qd.mon = persistent_mon

def snap(ppm):
    path = 'C:/Temp/gshots/' + ppm + '.ppm'
    if os.path.exists(path):
        os.remove(path)
    qd.mon('screendump %s' % path, wait=0.4)
    for _ in range(40):
        if os.path.exists(path) and os.path.getsize(path) > 100:
            time.sleep(0.3)
            data = open(path, 'rb').read()
            parts = data.split(None, 4)
            if parts[0] == b'P6':
                w, h = int(parts[1]), int(parts[2])
                if len(parts[4]) >= w * h * 3:
                    return w, h, parts[4]
        time.sleep(0.3)
    return None

def diffcols(a, b, w, h, y0, y1):
    cols = set()
    for y in range(y0, min(y1, h)):
        row = y * w * 3
        for x in range(w):
            i = row + x * 3
            if a[i] != b[i] or a[i+1] != b[i+1] or a[i+2] != b[i+2]:
                cols.add(x)
    return sorted(cols) if cols else []

# clamp hard to corner (repeat to defeat per-call clamping)
for _ in range(5):
    qd.mon('mouse_move -500 -500', wait=0.15)
time.sleep(0.5)

s1 = snap('msa')
# move pure x by the argument
dx = int(sys.argv[1]) if len(sys.argv) > 1 else 400
qd.mon('mouse_move %d 0' % dx, wait=0.3)
time.sleep(0.5)
s2 = snap('msb')
if s1 and s2:
    w, h, a = s1
    _, _, b = s2
    # scan the top 60 rows (cursor pinned at y=0 area after clamp)
    cols = diffcols(a, b, w, h, 0, 60)
    if cols:
        print('moved cols %d..%d  (input dx=%d)' % (cols[0], cols[-1], dx))
    else:
        print('no diff in top rows')
