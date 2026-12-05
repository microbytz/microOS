# QMP driver for the DLGTEST comdlg32 picker verification.
# The picker dialog is a winebox window at (140,90) size 460x330:
#   LISTBOX child at client (8,8) 428x224, rows ~10px
#   EDIT at (8,240), OK button at (316,240) 120x24, Cancel at (316,272)
# Client coords are relative to the window's content origin — winebox
# top-level windows map client (0,0) a few px inside the frame; the title
# bar is ~20px (verified empirically via screendump if the click misses).
import socket, json, time, sys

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
        self.hmc("mouse_move %d %d" % (dx, dy)); time.sleep(0.02)
    def buttons(self, bits):
        self.hmc("mouse_button %d" % bits)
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

def click(q):
    q.buttons(1); time.sleep(0.15)
    q.buttons(0); time.sleep(0.15)

def main():
    q = Q()
    clamp_origin(q)
    # picker window (140,90). Title bar ~20px + frame: content origin
    # roughly (140+3, 90+22). Listbox rows start ~(+8,+8) row height 10.
    # Click row 1 center: x=140+3+8+60, y=90+22+8+5
    goto(q, 211, 125); click(q)
    time.sleep(0.5)
    q.dump('dlg_shot1.ppm')
    # OK button center: x=140+3+316+60, y=90+22+240+12
    goto(q, 519, 364); click(q)
    time.sleep(1.0)
    q.dump('dlg_shot2.ppm')
    print("driven: row click + OK click, screendumps saved")

if __name__ == '__main__':
    main()
