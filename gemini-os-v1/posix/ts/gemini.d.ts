// gemini.d.ts — type declarations for the QuickJS gemini native module.
// Included in every host-side compile; makes the in-OS API fully typed.

declare const gemini: {
    /** Create a window; returns the handle (0 on failure). */
    winCreate(x: number, y: number, w: number, h: number, title: string): number;
    fillRect(win: number, x: number, y: number, w: number, h: number, color: number): void;
    drawString(win: number, x: number, y: number, s: string, color: number): void;
    setPixel(win: number, x: number, y: number, color: number): void;
    /** Non-blocking: character of first pending key event, 0 when none. */
    pollKey(win: number): number;
    /** Start a tone (Hz); stop with 0. */
    beep(freq: number): void;
    /** Cooperative sleep; also resets the runaway-script interrupt budget. */
    sleepMs(ms: number): void;
    /** PIT ticks (~18.2 Hz). */
    ticks(): number;
    /** File contents or null when missing/unreadable. */
    readFile(path: string): string | null;
    /** Writes only succeed under /APPDATA (kernel sandbox). */
    writeFile(path: string, data: string): boolean;

    readonly BLACK: number;
    readonly WHITE: number;
    readonly RED: number;
    readonly GREEN: number;
    readonly BLUE: number;
    readonly YELLOW: number;
    readonly CYAN: number;
    readonly MAGENTA: number;
    readonly GRAY: number;
};

declare function print(...args: any[]): void;
declare const console: {
    log(...args: any[]): void;
    error(...args: any[]): void;
};
