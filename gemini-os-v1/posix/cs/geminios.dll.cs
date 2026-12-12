// geminios.dll.cs — managed wrapper over the GeminiOS internal calls in DNA
// (native side: vendor/dotnetanywhere/dna/GeminiOS.Gem.c). Compiles to
// GEMINIOS.DLL; reference it from C# programs to open real Gemini windows,
// draw, poll keys and use the speaker. Mirrors the BASIC/MicroPython gfx API.
using System;
using System.Runtime.CompilerServices;

namespace GeminiOS {

    public static class Gem {

        // Colors are 0x00RRGGBB, same as the kernel GUI syscalls.
        public const int BLACK   = 0x000000;
        public const int WHITE   = 0xFFFFFF;
        public const int RED     = 0xFF0000;
        public const int GREEN   = 0x00FF00;
        public const int BLUE    = 0x0000FF;
        public const int YELLOW  = 0xFFFF00;
        public const int CYAN    = 0x00FFFF;
        public const int MAGENTA = 0xFF00FF;
        public const int GRAY    = 0x808080;

        // Create a window; returns the handle (0 on failure).
        [MethodImpl(MethodImplOptions.InternalCall)]
        public static extern int WinCreate(int x, int y, int w, int h, string title);

        [MethodImpl(MethodImplOptions.InternalCall)]
        public static extern void FillRect(int win, int x, int y, int w, int h, int color);

        [MethodImpl(MethodImplOptions.InternalCall)]
        public static extern void DrawString(int win, int x, int y, string s, int color);

        [MethodImpl(MethodImplOptions.InternalCall)]
        public static extern void SetPixel(int win, int x, int y, int color);

        // Non-blocking: character of first pending key event, 0 when none.
        [MethodImpl(MethodImplOptions.InternalCall)]
        public static extern int PollKey(int win);

        // Start a tone (Hz), or stop it with freq 0.
        [MethodImpl(MethodImplOptions.InternalCall)]
        public static extern void Beep(int freq);

        [MethodImpl(MethodImplOptions.InternalCall)]
        public static extern void SleepMs(int ms);

        // PIT ticks (~18.2 Hz).
        [MethodImpl(MethodImplOptions.InternalCall)]
        public static extern int Ticks();
    }
}
