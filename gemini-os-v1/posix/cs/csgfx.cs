// csgfx.cs — C# graphics demo: opens a real Gemini window via GeminiOS.dll,
// draws, beeps, waits for a keypress. Console markers verify each stage.
using System;
using GeminiOS;

class CsGfx {

    static void Main(string[] args) {
        Console.WriteLine("csgfx starting");

        int win = Gem.WinCreate(260, 160, 300, 200, "C# GFX");
        if (win == 0) {
            Console.WriteLine("window create failed");
            return;
        }
        Console.WriteLine("window created");

        Gem.FillRect(win, 0, 0, 300, 200, Gem.BLUE);
        Gem.FillRect(win, 20, 20, 120, 60, Gem.YELLOW);
        Console.WriteLine("rects drawn");

        for (int i = 0; i < 100; i++) {
            Gem.SetPixel(win, 160 + i, 20 + i, 0xFFFFFF);
        }
        Console.WriteLine("pixels drawn");

        Gem.DrawString(win, 24, 28, "C# window!", 0xFF0000);
        Gem.DrawString(win, 24, 100, "press any key", 0xFFFFFF);
        Console.WriteLine("text drawn");

        Gem.Beep(880);
        Gem.SleepMs(200);
        Gem.Beep(0);
        Console.WriteLine("beep done");

        int key = 0;
        int start = Gem.Ticks();
        // poll for a key, but never hang forever (~2000 ticks = 110s max)
        while (key == 0 && Gem.Ticks() - start < 2000) {
            key = Gem.PollKey(win);
            Gem.SleepMs(50);
        }
        Console.WriteLine("key: " + key.ToString());
        Console.WriteLine("csgfx done");
    }
}
