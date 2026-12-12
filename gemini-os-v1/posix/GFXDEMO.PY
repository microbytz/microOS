# gemini os native graphics demo (micropython)
import gemini

win = gemini.window(140, 110, 320, 200, "python gfx demo")
if win == 0:
    print("no window - graphics unavailable")
else:
    gemini.rect(win, 0, 0, 320, 200, 0x102030)
    gemini.text(win, 10, 8, "micropython gfx", 0xFFFFFF)
    for i in range(32):
        gemini.pixel(win, 20 + i, 40 + i, 0xFF0000 + 0x100 * i)
    gemini.rect(win, 20, 90, 60, 30, 0x00CC00)
    gemini.text(win, 20, 140, "press any key to exit", 0xFFFF00)
    gemini.beep(880)
    gemini.sleep(80)
    gemini.beep(0)
    key = 0
    while key == 0:
        ev = gemini.poll(win)
        if ev and ev[0] == gemini.KEY:
            key = ev[1]
        else:
            gemini.sleep(50)
    gemini.beep(440)
    gemini.sleep(80)
    gemini.beep(0)
    print("gfx done key", key)
print("GFXDEMO.PY DONE")
