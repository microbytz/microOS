"use strict";
// tsgfx.ts — TypeScript graphics demo: opens a real Gemini window through the
// typed gemini API, draws, beeps, polls keys with a bounded timeout.
// Console markers verify each stage in the serial log.
var Stage;
(function (Stage) {
    Stage[Stage["Window"] = 0] = "Window";
    Stage[Stage["Rects"] = 1] = "Rects";
    Stage[Stage["Pixels"] = 2] = "Pixels";
    Stage[Stage["Text"] = 3] = "Text";
    Stage[Stage["Beep"] = 4] = "Beep";
    Stage[Stage["Poll"] = 5] = "Poll";
})(Stage || (Stage = {}));
function marker(stage, msg) {
    print("tsgfx: " + msg);
}
function diagonal(win, origin, len, color) {
    for (let i = 0; i < len; i++) {
        gemini.setPixel(win, origin.x + i, origin.y + i, color);
    }
}
function pick(arr, idx) {
    return arr[idx % arr.length];
}
marker(Stage.Window, "starting");
const win = gemini.winCreate(300, 240, 300, 200, "TS GFX");
if (win === 0) {
    print("tsgfx: window create failed");
}
else {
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
    const freqs = [660, 880, 550];
    gemini.beep(pick(freqs, 1));
    gemini.sleepMs(200);
    gemini.beep(0);
    print("tsgfx: beep done");
    let key = 0;
    const start = gemini.ticks();
    // bounded poll — never hang a boot test (~2000 ticks = 110s max)
    while (key === 0 && gemini.ticks() - start < 2000) {
        key = gemini.pollKey(win);
        gemini.sleepMs(50);
    }
    print("tsgfx: key " + key);
    print("tsgfx: done");
}
