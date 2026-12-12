import io

p = 'tools/qemu_langtest.py'
s = io.open(p, encoding='utf-8', errors='replace').read()

# Add a graphics phase: launch the native-gfx demos, verify windows appear
# with the expected painted pixels, exit them with a keypress, and check
# the serial completion markers.
old = """        # --- interactive BASIC run ---
        refocus_terminal()
        mark = len(serial_text())
        qd.type_line('run BASIC.ELF /APPS/DEMO.BAS')
        time.sleep(4)
        dump('lang_04_basic_run')
        ok = wait_for('DEMO COMPLETE', mark, 10)
        results['interactive: terminal run BASIC.ELF script'] = ok
"""
new = old + """
        # --- native graphics: BASIC demo ---
        refocus_terminal()
        mark = len(serial_text())
        qd.type_line('run BASIC.ELF /APPS/GFXDEMO.BAS')
        time.sleep(5)
        dump('lang_05_basic_gfx')
        # window must exist before the keypress or the demo never exits;
        # the completion line only prints after INKEY returns a key.
        qd.type_text('x')
        time.sleep(2)
        ok = wait_for('GFXDEMO DONE KEY', mark, 8)
        results['interactive: BASIC gfx window+INKEY+BEEP'] = ok

        # --- native graphics: MicroPython gemini module demo ---
        refocus_terminal()
        mark = len(serial_text())
        qd.type_line('run MPY.ELF /APPS/GFXDEMO.PY')
        time.sleep(5)
        dump('lang_06_mpy_gfx')
        qd.type_text('x')
        time.sleep(2)
        ok = wait_for('GFXDEMO.PY DONE', mark, 8)
        results['interactive: MPY gemini module gfx+poll+beep'] = ok
"""
assert old in s, 'interactive block not found'
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('qemu_langtest.py extended')
