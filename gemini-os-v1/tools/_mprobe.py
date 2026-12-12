"""Cursor feedback probe: move the mouse, screendump before/after, and
report the pixel-diff bounding box so we can see where the cursor went."""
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
            time.sleep(0.3)  # let it finish writing
            data = open(path, 'rb').read()
            parts = data.split(None, 4)
            if parts[0] == b'P6':
                w, h = int(parts[1]), int(parts[2])
                if len(parts[4]) >= w * h * 3:
                    return w, h, parts[4]
        time.sleep(0.3)
    return None

def diff(a, b, w, h):
    xs, ys = [], []
    for y in range(h):
        row = y * w * 3
        for x in range(w):
            i = row + x * 3
            if a[i] != b[i] or a[i+1] != b[i+1] or a[i+2] != b[i+2]:
                xs.append(x); ys.append(y)
    if not xs:
        return None
    return min(xs), min(ys), max(xs), max(ys), len(xs)

dx, dy = int(sys.argv[1]), int(sys.argv[2])
s1 = snap('mpa')
print('snap1', 'ok' if s1 else 'fail')
qd.mon('mouse_move %d %d' % (dx, dy), wait=0.3)
time.sleep(0.5)
s2 = snap('mpb')
print('snap2', 'ok' if s2 else 'fail')
if s1 and s2:
    w, h, a = s1
    _, _, b = s2
    print('diff bbox:', diff(a, b, w, h))
