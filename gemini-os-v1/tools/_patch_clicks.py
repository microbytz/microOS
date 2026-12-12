import io

p = 'tools/qemu_langtest.py'
s = io.open(p, encoding='utf-8', errors='replace').read()

# Replace the fragile click usage with calibrated absolute clicking and a
# start-menu terminal launch.
old = """qd.mon = persistent_mon
"""
new = """qd.mon = persistent_mon

# ---- calibrated absolute clicking --------------------------------------
# The OS mouse driver scales PS/2 deltas (measured ~1.8x with the default
# profile), so naive relative moves overshoot. Clamp hard to the top-left
# corner first, then move with the scale divided out.
MOUSE_SCALE = 1.8


def click_abs(x, y):
    for _ in range(5):
        qd.mon('mouse_move -500 -500', wait=0.1)
    qd.mon('mouse_move %d %d' % (round(x / MOUSE_SCALE), round(y / MOUSE_SCALE)), wait=0.2)
    qd.mon('mouse_button 1', wait=0.08)
    qd.mon('mouse_button 0', wait=0.15)


def open_terminal():
    # START button at (65,733); menu item 3 TERMINAL at (120,466).
    click_abs(65, 733)
    time.sleep(1.2)
    click_abs(120, 466)
    time.sleep(2.0)
"""
assert old in s
s = s.replace(old, new, 1)

# swap the broken terminal-opening click for the menu path
old = """        # open terminal
        qd.click(121, 740)
        time.sleep(1.5)
"""
new = """        # open terminal through the start menu (calibrated clicking)
        open_terminal()
"""
assert old in s
s = s.replace(old, new, 1)

# refocus_terminal uses qd.click too — make it calibrated
old = """def refocus_terminal():
    # Each `run` pops a console window that grabs focus; click back into the
    # terminal window body (created at (100,100), 500x350) before typing.
    qd.click(350, 280)
    time.sleep(0.8)
"""
new = """def refocus_terminal():
    # Each `run` pops a console window that grabs focus; click back into the
    # terminal window body (created at (100,100), 500x350) before typing.
    click_abs(350, 280)
    time.sleep(0.8)
"""
assert old in s
s = s.replace(old, new, 1)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('clicks patched')
