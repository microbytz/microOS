// Rust GUI parity demo for the Gemini SDK ABI.
#![no_std]
#![no_main]

extern crate gemini;

use gemini::print_str;
use gemini::gui::Window;
use gemini::process;

fn fail(msg: &str) -> i32 {
    print_str(msg);
    1
}

#[no_mangle]
pub extern "C" fn main(_argc: i32, _argv: *const *const u8) -> i32 {
    print_str("RUSTGFX:start\n");
    let win = match Window::create_content(90, 90, 96, 64, "Rust Gemini") {
        Ok(w) => w,
        Err(_) => return fail("RUSTGFX:create-fail\n"),
    };
    if win.fill_rect(0, 0, 96, 64, 0x20344a).is_err() ||
       win.draw_string(6, 8, "Rust GUI", 0xffffff).is_err() {
        return fail("RUSTGFX:draw-fail\n");
    }
    print_str("RUSTGFX:window\n");

    let pixels = [0x44cc88u32, 0x88cc44, 0x88cc44, 0x44cc88];
    if win.blit(8, 24, 2, 2, &pixels).is_err() {
        return fail("RUSTGFX:blit-fail\n");
    }
    let mut readback = [0u32; 4];
    if win.read_pixels(8, 24, 2, 2, &mut readback).is_err() {
        return fail("RUSTGFX:read-fail\n");
    }
    let mut ok = true;
    for i in 0..4 {
        if (readback[i] & 0xffffff) != pixels[i] { ok = false; }
    }
    if !ok {
        return fail("RUSTGFX:pixels-fail\n");
    }
    print_str("RUSTGFX:pixels\n");

    let _ = win.set_title("Rust Gemini 1.3");
    let _ = gemini::gui::beep(880);
    process::sleep_ms(30);
    let _ = gemini::gui::beep(0);
    print_str("RUSTGFX:done\n");
    0
}
