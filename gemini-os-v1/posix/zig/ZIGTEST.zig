// Zig test app for Gemini OS — freestanding i386pe object linked against
// gemlibc like every other posix app. No std; extern "C" declarations for
// our libc surface (stdio via printf) keep the object free of Zig's OS
// layer. Drop more .zig files in posix/zig/ — each becomes a .ELF.

const std = @import("std");

extern fn printf(fmt: [*:0]const u8, ...) c_int;
extern fn fopen(path: [*:0]const u8, mode: [*:0]const u8) ?*anyopaque;
extern fn fgets(buf: [*]u8, n: c_int, f: *anyopaque) ?[*:0]u8;
extern fn fclose(f: *anyopaque) c_int;
extern fn puts(s: [*:0]const u8) c_int;

fn fib(n: u32) u32 {
    if (n < 2) return n;
    return fib(n - 1) + fib(n - 2);
}

fn gcd(a: u32, b: u32) u32 {
    var x = a;
    var y = b;
    while (y != 0) {
        const t = x % y;
        x = y;
        y = t;
    }
    return x;
}

const Pair = struct { a: i32, b: i32 };

export fn main(argc: c_int, argv: [*c][*:0]u8, envp: [*c][*:0]u8) callconv(.c) c_int {
    _ = argv;
    _ = envp;
    _ = printf("ZIG:argc=%d\n", argc);

    // 64-bit math (compiler-rt free on i386 via native pairs? verify)
    var big: u64 = 0xFFFFFFFF;
    big = big *% 3 +% 1;
    _ = printf("ZIG:u64=%llu\n", big);

    _ = printf("ZIG:fib(20)=%u\n", fib(20));
    _ = printf("ZIG:gcd=%u\n", gcd(1071, 462));

    // comptime + generics + error unions
    const v = comptime blk: {
        var s: u32 = 0;
        for ([_]u32{ 1, 2, 3, 4, 5, 6, 7, 8, 9 }) |x| s += x * x;
        break :blk s;
    };
    _ = printf("ZIG:comptime=%u\n", v);

    const p = Pair{ .a = 21, .b = 2 };
    _ = printf("ZIG:struct=%d\n", p.a * p.b);

    // string handling via slices
    const msg = "hello zig world";
    var rev_buf: [64]u8 = undefined;
    var i: usize = 0;
    var j: usize = msg.len;
    while (j > 0) {
        j -= 1;
        rev_buf[i] = msg[j];
        i += 1;
    }
    rev_buf[i] = 0;
    _ = printf("ZIG:rev=%s\n", rev_buf[0..i :0].ptr);

    // file I/O through gemlibc
    const f = fopen("/APPS/ZIGTEST.TXT", "r");
    if (f) |fp| {
        var line: [128]u8 = undefined;
        if (fgets(&line, line.len, fp)) |s| {
            _ = printf("ZIG:file=%s", s);
        }
        _ = fclose(fp);
    } else {
        _ = printf("ZIG:file=none\n");
    }

    _ = puts("ZIG:DONE");
    return 0;
}
