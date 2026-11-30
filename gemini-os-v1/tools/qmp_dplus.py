# QMP input-injection driver for D+ interaction tests.
# PS/2 quirks handled here:
#  - each mouse_move QMP cmd = one packet, deltas clamped to +-127 by QEMU
#  - OS scales each int8 delta by (speed+1)/5 = 6/5 (integer div) -> ~1.2x
#  - button edges are only flushed by a subsequent motion packet
import socket, json, sys, time, struct

QMP = ('127.0.0.1', 4444)
SCALE_NUM, SCALE_DEN = 9, 5   # user_profile mouse_speed=8 -> (8+1)/5 = 1.8x

class Q:
    def __init__(self):
        self.s = socket.create_connection(QMP, 10)
        self.f = self.s.makefile('rw')
        self.f.readline()                      # greeting
        self.cmd({"execute": "qmp_capabilities"})

    def cmd(self, obj):
        self.f.write(json.dumps(obj) + "\r\n"); self.f.flush()
        while True:
            m = json.loads(self.f.readline())
            if 'return' in m or 'error' in m:
                return m

    def hmc(self, line):
        return self.cmd({"execute": "human-monitor-command",
                         "arguments": {"command-line": line}})

    def move(self, dx, dy):       # raw deltas, one packet each (|d|<=127)
        self.hmc("mouse_move %d %d" % (dx, dy)); time.sleep(0.02)

    def buttons(self, bits):
        self.hmc("mouse_button %d" % bits)

    def key(self, k):
        self.hmc("sendkey %s" % k)

    def dump(self, fn):
        self.cmd({"execute": "screendump", "arguments": {"filename": fn}})

# ---- cursor model: we track absolute position ourselves -----------------
cur = [0, 0]

def _delta_for(px):
    """raw int8 delta d minimizing |d*6/5 - px|, clamped to +-127."""
    d0 = max(-127, min(127, int(round(px * SCALE_DEN / SCALE_NUM))))
    best, bd = 1 << 30, 0
    for d in range(d0 - 2, d0 + 3):
        if d < -127 or d > 127 or d == 0:
            continue
        moved = int(d * SCALE_NUM / SCALE_DEN)
        if abs(moved - px) < best:
            best, bd = abs(moved - px), d
    return bd

def clamp_origin(q):
    for _ in range(10):
        q.move(-127, -127)
    cur[0] = cur[1] = 0

def goto(q, x, y):
    while cur[0] != x or cur[1] != y:
        rx, ry = x - cur[0], y - cur[1]
        dx = _delta_for(rx) if rx else 0
        dy = _delta_for(ry) if ry else 0
        if not dx and not dy:
            break
        # PS/2 moves are one packet: emit dx then dy as separate tiny moves
        if dx:
            q.move(dx, 0); cur[0] += int(dx * SCALE_NUM / SCALE_DEN)
        if dy:
            q.move(0, dy); cur[1] += int(dy * SCALE_NUM / SCALE_DEN)
    return cur[0] == x and cur[1] == y

def click(q):
    q.buttons(1); time.sleep(0.1)
    q.buttons(0); time.sleep(0.1)

# ---- PPM helpers ---------------------------------------------------------
def load_ppm(fn):
    with open(fn, 'rb') as fh:
        assert fh.readline().strip() == b'P6'
        line = fh.readline()
        while line.startswith(b'#'):
            line = fh.readline()
        w, h = map(int, line.split())
        fh.readline()
        data = fh.read(w * h * 3)
    return w, h, data

def find_color(data, w, x0, y0, x1, y1, pred):
    """return centroid of pixels matching pred(r,g,b) in rect."""
    sx = sy = n = 0
    for y in range(y0, y1):
        base = y * w * 3
        for x in range(x0, x1):
            i = base + x * 3
            if pred(data[i], data[i+1], data[i+2]):
                sx += x; sy += y; n += 1
    return (sx // n, sy // n, n) if n else (None, None, 0)

if __name__ == '__main__':
    q = Q()
    act = sys.argv[1] if len(sys.argv) > 1 else 'probe'
    if act == 'dump':
        q.dump(sys.argv[2]); print('dumped', sys.argv[2])
    elif act == 'probe':
        clamp_origin(q)
        q.dump('probe.ppm'); print('cursor at origin; dumped probe.ppm')
    elif act == 'goto':
        goto(q, int(sys.argv[2]), int(sys.argv[3]))
        print('cursor now at model pos', cur)
    elif act == 'click':
        click(q); print('clicked at', cur)
