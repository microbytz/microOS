// Zig GUI demo for Gemini OS — same gemkit int-0x80 surface as the C apps,
// expressed with Zig inline asm. Opens a window, draws rects/pixels/text,
// beeps, sleeps, polls for a key, exits. Serial markers: ziggfx:*.

const std = @import("std");

extern fn printf(fmt: [*:0]const u8, ...) c_int;

// ---- gemkit syscall surface (mirrors posix/gemkit.h) ----
const SYS_GET_TICKS: u32 = 0;
const SYS_FILL_RECT: u32 = 3;
const SYS_DRAW_STRING: u32 = 4;
const SYS_SET_PIXEL: u32 = 5;
const SYS_WIN_CREATE: u32 = 6;
const SYS_SLEEP: u32 = 11;
const SYS_POLL: u32 = 16;
const SYS_BEEP: u32 = 81;

fn sys0(num: u32) u32 {
    return asm volatile ("int $0x80"
        : [ret] "={eax}" (-> u32),
        : [num] "{eax}" (num),
        : .{ .memory = true });
}

fn sys1(num: u32, a: u32) u32 {
    return asm volatile ("int $0x80"
        : [ret] "={eax}" (-> u32),
        : [num] "{eax}" (num), [a] "{ebx}" (a),
        : .{ .memory = true });
}

fn sys2(num: u32, a: u32, b: u32) u32 {
    return asm volatile ("int $0x80"
        : [ret] "={eax}" (-> u32),
        : [num] "{eax}" (num), [a] "{ebx}" (a), [b] "{ecx}" (b),
        : .{ .memory = true });
}

fn sys5(num: u32, a: u32, b: u32, c: u32, d: u32, e: u32) u32 {
    return asm volatile ("int $0x80"
        : [ret] "={eax}" (-> u32),
        : [num] "{eax}" (num), [a] "{ebx}" (a), [b] "{ecx}" (b),
          [c] "{edx}" (c), [d] "{esi}" (d), [e] "{edi}" (e),
        : .{ .memory = true });
}

const Win = usize;
const Event = extern struct { ty: u32, d0: u32, d1: u32, d2: u32 };

const C_RED: u32 = 0x000000FF;
const C_GREEN: u32 = 0x0000FF00;
const C_BLUE: u32 = 0x00FF0000;
const C_WHITE: u32 = 0x00FFFFFF;
const C_BLACK: u32 = 0x00000000;

fn win_create(x: i32, y: i32, w: i32, h: i32, title: [*:0]const u8) Win {
    return @intCast(sys5(SYS_WIN_CREATE, @bitCast(x), @bitCast(y),
        (@as(u32, @bitCast(w)) << 16) | @as(u32, @bitCast(h)),
        @intCast(@intFromPtr(title)), 0));
}

fn fill_rect(win: Win, x: i32, y: i32, w: i32, h: i32, color: u32) void {
    _ = sys5(SYS_FILL_RECT, @intCast(win), @bitCast(x), @bitCast(y),
        (@as(u32, @bitCast(w)) << 16) | @as(u32, @bitCast(h)), color);
}

fn draw_string(win: Win, x: i32, y: i32, s: [*:0]const u8, color: u32) void {
    _ = sys5(SYS_DRAW_STRING, @intCast(win), @bitCast(x), @bitCast(y),
        @intCast(@intFromPtr(s)), color);
}

fn set_pixel(win: Win, x: i32, y: i32, color: u32) void {
    _ = sys5(SYS_SET_PIXEL, @intCast(win), @bitCast(x), @bitCast(y), 0, color);
}

fn poll_event(win: Win, ev: *Event) i32 {
    return @intCast(sys2(SYS_POLL, @intCast(win), @intCast(@intFromPtr(ev))));
}

fn beep(freq: u32) void {
    _ = sys1(SYS_BEEP, freq);
}

fn sleep_ms(ms: u32) void {
    const tks = (ms * 18) / 1000;
    _ = sys1(SYS_SLEEP, if (tks != 0) tks else 1);
}

fn ticks() u32 {
    return sys0(SYS_GET_TICKS);
}

export fn main(argc: c_int, argv: [*c][*:0]u8, envp: [*c][*:0]u8) callconv(.c) c_int {
    _ = argc;
    _ = argv;
    _ = envp;
    _ = printf("ziggfx: starting\n");

    const win = win_create(100, 100, 320, 200, "Zig on Gemini OS");
    if (win == 0) {
        _ = printf("ziggfx: win_create failed\n");
        return 1;
    }
    _ = printf("ziggfx: window created\n");

    fill_rect(win, 0, 0, 320, 200, C_WHITE);
    fill_rect(win, 10, 10, 140, 80, C_RED);
    fill_rect(win, 170, 10, 140, 80, C_GREEN);
    fill_rect(win, 10, 110, 140, 80, C_BLUE);
    fill_rect(win, 170, 110, 140, 80, C_BLACK);
    _ = printf("ziggfx: rects drawn\n");

    var x: i32 = 0;
    while (x < 320) : (x += 4) {
        set_pixel(win, x, 199 -| @as(i32, @intCast(@rem(x, 200))), C_RED);
    }
    _ = printf("ziggfx: pixels drawn\n");

    draw_string(win, 12, 20, "ZIG native!", C_WHITE);
    draw_string(win, 12, 40, "comptime + asm + gemkit", C_WHITE);
    draw_string(win, 12, 130, "tick=", C_WHITE);
    _ = printf("ziggfx: text drawn\n");

    beep(880);
    sleep_ms(120);
    beep(0);
    _ = printf("ziggfx: beep done\n");

    var ev: Event = undefined;
    var key: u32 = 0;
    var spins: u32 = 0;
    while (spins < 300) : (spins += 1) {
        if (poll_event(win, &ev) == 1 and ev.ty == 1) {
            key = ev.d0;
            break;
        }
        sleep_ms(10);
    }
    _ = printf("ziggfx: key %u ticks=%u\n", key, ticks());

    fill_rect(win, 0, 0, 320, 200, C_WHITE);
    draw_string(win, 12, 90, "done - closing", C_BLACK);
    sleep_ms(200);
    _ = printf("ziggfx: done\n");
    return 0;
}
