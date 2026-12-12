// tsgfx.ts — TypeScript graphics demo: opens a real Gemini window through the
// typed gemini API, draws, beeps, polls keys with a bounded timeout.
// Console markers verify each stage in the serial log.

interface Point { x: number; y: number; }

enum Stage { Window, Rects, Pixels, Text, Beep, Poll }

function marker(stage: Stage, msg: string): void {
    print("tsgfx: " + msg);
}

function diagonal(win: number, origin: Point, len: number, color: number): void {
    for (let i = 0; i < len; i++) {
        gemini.setPixel(win, origin.x + i, origin.y + i, color);
    }
}

function pick<T>(arr: T[], idx: number): T {
    return arr[idx % arr.length];
}

marker(Stage.Window, "starting");

const win: number = gemini.winCreate(300, 240, 300, 200, "TS GFX");
if (win === 0) {
    print("tsgfx: window create failed");
} else {
    print("tsgfx: window created");

    gemini.fillRect(win, 0, 0, 300, 200, gemini.BLUE);
    gemini.fillRect(win, 20, 20, 120, 60, gemini.YELLOW);
    print("tsgfx: rects drawn");

    diagonal(win, { x: 160, y: 20 }, 100, gemini.WHITE);
    print("tsgfx: pixels drawn");

    gemini.drawString(win, 24, 28, "TypeScript!", gemini.RED);
    gemini.drawString(win, 24, 100, "press any key", gemini.WHITE);
    print("tsgfx: text drawn");

    // generic function + typed arrays — compile-time type exercise
    const freqs: number[] = [660, 880, 550];
    gemini.beep(pick(freqs, 1));
    gemini.sleepMs(200);
    gemini.beep(0);
    print("tsgfx: beep done");

    let key: number = 0;
    const start: number = gemini.ticks();
    // bounded poll — never hang a boot test (~2000 ticks = 110s max)
    while (key === 0 && gemini.ticks() - start < 2000) {
        key = gemini.pollKey(win);
        gemini.sleepMs(50);
    }
    print("tsgfx: key " + key);
    print("tsgfx: done");
}
