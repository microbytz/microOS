# QMP driver for solitaire bring-up: precise cursor control + taskbar probing.
# Reuses the motion math proven in qmp_dplus.py (scale 9/5, +-127 clamping).
import socket, json, sys, time

QMP = ('127.0.0.1', 4444)
SCALE_NUM, SCALE_DEN = 9, 5

class Q:
    def __init__(self):
        self.s = socket.create_connection(QMP, 10)
        self.f = self.s.makefile('rw')
        self.f.readline()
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

    def move(self, dx, dy):
        self.hmc("mouse_move %d %d" % (dx, dy)); time.sleep(0.03)

    def buttons(self, bits):
        self.hmc("mouse_button %d" % bits); time.sleep(0.05)

    def key(self, k):
        self.hmc("sendkey %s" % k); time.sleep(0.05)

    def dump(self, fn):
        self.cmd({"execute": "screendump", "arguments": {"filename": fn}})

cur = [0, 0]

def _delta_for(px):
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
        if dx:
            q.move(dx, 0); cur[0] += int(dx * SCALE_NUM / SCALE_DEN)
        if dy:
            q.move(0, dy); cur[1] += int(dy * SCALE_NUM / SCALE_DEN)
    return cur[0] == x and cur[1] == y

def click(q):
    q.buttons(1); time.sleep(0.12)
    q.buttons(0); time.sleep(0.12)

if __name__ == '__main__':
    q = Q()
    act = sys.argv[1] if len(sys.argv) > 1 else 'probe'
    if act == 'taskbar':
        # click each window button in the taskbar, dump after each
        clamp_origin(q)
        xs = [128, 178, 230, 278, 326]
        for i, x in enumerate(xs):
            goto(q, x, 729)
            click(q)
            time.sleep(1.2)
            q.dump('tb%d.ppm' % i)
            print('clicked button', i, 'at x', x, 'dumped tb%d.ppm' % i)
    elif act == 'goto':
        goto(q, int(sys.argv[2]), int(sys.argv[3]))
        print('at', cur)
    elif act == 'click':
        goto(q, int(sys.argv[2]), int(sys.argv[3]))
        click(q)
        print('clicked', cur)
    elif act == 'dump':
        q.dump(sys.argv[2]); print('dumped', sys.argv[2])
    elif act == 'clamp':
        clamp_origin(q); print('clamped')
