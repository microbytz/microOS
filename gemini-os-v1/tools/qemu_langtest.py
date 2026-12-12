#!/usr/bin/env python3
"""QEMU monitor automation for the MicroPython/BASIC language-runtime test.

Assumes QEMU is already running with:
  -serial file:serial_drive.log  -monitor tcp:127.0.0.1:4444,server,nowait

Phase 1 (primary): the kernel boot self-tests already launch
  MPY.ELF -e ...           (inline code + open()/read())
  MPY.ELF /APPS/DEMO.PY    (script mode, list ops, file write+readback)
  BASIC.ELF /APPS/DEMO.BAS (FOR/NEXT, IF/THEN, GOSUB/RETURN, PRINT)
so their expected output is simply grepped out of the serial log.

Phase 2 (interactive): type `run` commands into the terminal window to
exercise the interactive launch path and the MPY REPL banner.
"""
import os
import socket
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_drive as qd

# ---- persistent monitor connection -------------------------------------
# qemu_drive.mon() connects per command; hundreds of rapid connect/close
# cycles wedge QEMU's single-client TCP listener (seen as ECONNREFUSED mid
# test). Monkeypatch in a persistent connection instead.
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
                    while _sock.recv(65536):
                        break
                except socket.timeout:
                    pass
            return
        except OSError:
            try:
                _sock.close()
            except Exception:
                pass
            _sock = None
            time.sleep(0.5)


qd.mon = persistent_mon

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
    # The taskbar quicklaunch bar has a terminal icon at ~(120,733) — unlike
    # the START menu it is never covered by windows and needs a single click.
    click_abs(120, 733)
    time.sleep(2.0)


def dump(name):
    # Screenshots are auxiliary evidence — the serial log is the real check.
    try:
        qd.dump(name)
    except Exception as e:
        print('screendump %s failed (nonfatal): %s' % (name, e))


def serial_text():
    try:
        with open(qd.SERIAL_LOG, 'rb') as f:
            return f.read().decode('ascii', 'replace')
    except OSError:
        return ''


def wait_for(marker, since=0, timeout=20):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if marker in serial_text()[since:]:
            return True
        time.sleep(0.5)
    return False


def wait_quiet(quiet_secs=12, timeout=300):
    """Wait until the serial log stops growing — all boot-test processes
    have exited and no more output is streaming. Boot GUI windows/dialogs
    popping up during the test chain are the main source of click flakiness.
    """
    t0 = time.time()
    last = -1
    last_change = time.time()
    while time.time() - t0 < timeout:
        n = len(serial_text())
        if n != last:
            last = n
            last_change = time.time()
        elif time.time() - last_change >= quiet_secs:
            print('serial quiet after %.0fs' % (time.time() - t0))
            return True
        time.sleep(1)
    print('WARNING: serial never went quiet')
    return False


def type_verified(cmd, tries=4):
    """Type a command into the terminal, verifying via serial echo that the
    keystrokes actually landed in the terminal before pressing Enter.
    Refocuses and retries when focus was stolen by a stray window."""
    for attempt in range(tries):
        mark = len(serial_text())
        qd.type_text(cmd, delay=0.11)
        time.sleep(1.2)
        if cmd in serial_text()[mark:]:
            qd.press('ret')
            return True
        print('type_verified: echo missing (attempt %d), refocusing' % (attempt + 1))
        # clear whatever partial input may have landed, then refocus
        for _ in range(len(cmd) + 4):
            qd.press('backspace')
        refocus_terminal()
    qd.press('ret')
    return False


FOCUS_POINT = None


def refocus_terminal():
    # Use the session-calibrated point when known; default to the body
    # center (correct once the terminal is raised frontmost).
    pt = FOCUS_POINT or (300, 250)
    click_abs(*pt)
    time.sleep(0.8)


def calibrate_focus():
    # Click-hit reliability varies with window clutter and z-order, and
    # terminal input is invisible in serial — so probe candidate click
    # points by EXECUTION: type a known command and watch for its output.
    # The first point that produces output becomes the session focus point.
    global FOCUS_POINT
    candidates = [(300, 250), (115, 400), (200, 300), (250, 107), (115, 200)]
    probe = 'run MPY.ELF /APPS/DEMO.PY'
    for pt in candidates:
        click_abs(*pt)
        time.sleep(0.8)
        qd.press('ret')  # flush any half-typed line as a harmless command
        time.sleep(0.4)
        mark = len(serial_text())
        qd.type_text(probe, delay=0.11)
        time.sleep(0.5)
        qd.press('ret')
        if wait_for('demo complete', mark, 12):
            FOCUS_POINT = pt
            print('focus calibrated at', pt)
            return True
        print('focus probe missed at', pt)
    print('WARNING: focus calibration failed')
    return False


def run_and_wait(cmd, marker, timeout=25, tries=3):
    # Type a `run` command into the terminal and wait for the launched
    # app stdout marker in serial. Terminal input never echoes to serial,
    # so verification is purely by execution result; retries refocus and
    # retype. Enter is pressed first to flush any half-typed garbage line
    # (executes as a harmless empty/unknown command).
    for attempt in range(tries):
        refocus_terminal()
        qd.press('ret')
        time.sleep(0.4)
        mark = len(serial_text())
        qd.type_text(cmd, delay=0.11)
        time.sleep(0.6)
        qd.press('ret')
        if wait_for(marker, mark, timeout):
            return True
        print('run_and_wait: no marker for %r (attempt %d)' % (cmd, attempt + 1))
    return False


BOOT_EXPECTATIONS = [
    ('mpy inline eval (PY:42)', 'PY:42'),
    ('mpy inline file read (FILE:256)', 'FILE:256'),
    ('mpy DEMO.PY squares', 'squares: [1, 4, 9, 16, 25]'),
    ('mpy DEMO.PY file readback', 'file readback: python file io works'),
    ('mpy DEMO.PY completion', 'demo complete'),
    ('basic DEMO.BAS squares', 'SQUARE OF 5 IS 25'),
    ('basic DEMO.BAS gosub', 'GOSUB/RETURN WORK'),
    ('basic DEMO.BAS completion', 'DEMO COMPLETE'),
    ('csharp CSDEMO hello', 'csharp on gemini os'),
    ('csharp CSDEMO exceptions', 'exceptions work'),
    ('csharp CSDEMO completion', 'cs demo complete'),
]


def main():
    phase = sys.argv[1] if len(sys.argv) > 1 else 'all'
    if not qd.wait_boot(timeout=420):
        print('FAIL: boot marker never appeared')
        return 1

    results = {}

    # The desktop boot marker appears while the boot self-test PROCESSES
    # are still running in the background — under TCG they can take minutes
    # to finish. Grading (or clicking around) before they settle races with
    # their console windows popping up and stealing focus, so first wait
    # until every boot marker is present (or the timeout expires).
    boot_deadline = time.time() + 360
    while time.time() < boot_deadline:
        txt = serial_text()
        if all(marker in txt for _, marker in BOOT_EXPECTATIONS):
            break
        time.sleep(2)

    txt = serial_text()
    for name, marker in BOOT_EXPECTATIONS:
        results['boot: ' + name] = marker in txt

    # let the boot-test processes fully finish and output settle — boot
    # GUI tests keep opening windows/dialogs for minutes after the markers
    wait_quiet()

    if phase in ('all', 'interactive'):
        dump('lang_01_desktop')
        # open terminal through the start menu (calibrated clicking)
        open_terminal()
        time.sleep(1.5)
        calibrate_focus()

        # NOTE: the MPY REPL test runs LAST — its console window stays
        # behind as a zombie after exit and wrecks focus for later typing.

        # --- interactive MPY REPL banner (no args) — FIRST, while the
        # desktop is least cluttered; its live console would otherwise
        # accumulate focus problems for the later tests anyway.
        ok = run_and_wait('run MPY.ELF', 'MicroPython on Gemini OS', timeout=20)
        dump('lang_03_mpy_repl')
        results['interactive: mpy REPL banner'] = ok

        # --- interactive MPY script run through the terminal `run` path ---
        ok = run_and_wait('run MPY.ELF /APPS/DEMO.PY', 'demo complete')
        dump('lang_02_mpy_run')
        results['interactive: terminal run MPY.ELF script'] = ok

        # --- interactive BASIC run ---
        ok = run_and_wait('run BASIC.ELF /APPS/DEMO.BAS', 'DEMO COMPLETE')
        dump('lang_04_basic_run')
        results['interactive: terminal run BASIC.ELF script'] = ok

        # --- native graphics: BASIC demo ---
        # the gfx console window grabs focus when it opens, so the 'x'
        # keypress reaches its INKEY() loop without further clicking.
        refocus_terminal()
        qd.press('ret')
        time.sleep(0.4)
        mark = len(serial_text())
        qd.type_text('run BASIC.ELF /APPS/GFXDEMO.BAS', delay=0.11)
        qd.press('ret')
        time.sleep(6)
        dump('lang_05_basic_gfx')
        qd.type_text('x')
        ok = wait_for('GFXDEMO DONE KEY', mark, 20)
        if not ok:
            # retry once - focus may have missed the first time
            qd.type_text('x')
            ok = wait_for('GFXDEMO DONE KEY', mark, 10)
        results['interactive: BASIC gfx window+INKEY+BEEP'] = ok

        # --- native graphics: MicroPython gemini module demo ---
        refocus_terminal()
        qd.press('ret')
        time.sleep(0.4)
        mark = len(serial_text())
        qd.type_text('run MPY.ELF /APPS/GFXDEMO.PY', delay=0.11)
        qd.press('ret')
        time.sleep(6)
        dump('lang_06_mpy_gfx')
        qd.type_text('x')
        ok = wait_for('GFXDEMO.PY DONE', mark, 20)
        if not ok:
            qd.type_text('x')
            ok = wait_for('GFXDEMO.PY DONE', mark, 10)
        results['interactive: MPY gemini module gfx+poll+beep'] = ok


    print()
    failed = 0
    for name, ok in results.items():
        print(('PASS' if ok else 'FAIL') + ': ' + name)
        failed += 0 if ok else 1
    print('langtest %s' % ('OK' if not failed else 'FAILED (%d)' % failed))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
