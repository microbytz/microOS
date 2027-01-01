// Rust GUI parity demo for the Gemini SDK ABI.
#![no_std]
#![no_main]

extern crate gemini;

use gemini::print_str;
use gemini::fs;
use gemini::gui::{BitmapFont, Canvas, CanvasPoint, TtfChain, Window};
use gemini::process;

fn fail(msg: &str) -> i32 {
    print_str(msg);
    1
}

fn canvas_pixel_matches(win: &Window, x: i32, y: i32, expected: u32) -> bool {
    let mut pixel = [0u32; 1];
    win.read_pixels(x, y, 1, 1, &mut pixel).is_ok() && pixel[0] == expected
}

#[no_mangle]
pub extern "C" fn main(_argc: i32, _argv: *const *const u8) -> i32 {
    print_str("RUSTGFX:start\n");
    let win = match Window::create_content(90, 90, 96, 64, "Rust Gemini") {
        Ok(w) => w,
        Err(_) => return fail("RUSTGFX:create-fail\n"),
    };
    let mut canvas_pixels = [0u32; 32 * 16];
    let mut canvas = match Canvas::new(32, 16, &mut canvas_pixels) {
        Ok(c) => c,
        Err(_) => return fail("RUSTGFX:canvas-init-fail\n"),
    };
    canvas.clear(0x20344a);
    canvas.fill_rect(-2, -2, 4, 4, 0x55aaee);
    canvas.draw_rect(0, 0, 32, 16, 0xffffff);
    canvas.fill_rect(3, 3, 22, 8, 0x16846b);
    canvas.set_pixel(2, 2, 0xf0c040);
    if canvas.present(win, 0, 0).is_err() ||
       win.draw_string(6, 8, "Rust GUI", 0xffffff).is_err() {
        return fail("RUSTGFX:draw-fail\n");
    }
    print_str("RUSTGFX:window\n");
    let mut canvas_readback = [0u32; 9];
    if win.read_pixels(0, 0, 3, 3, &mut canvas_readback).is_err() ||
       canvas_readback[0] != 0xffffff || canvas_readback[4] != 0x55aaee ||
       canvas_readback[8] != 0xf0c040 {
        return fail("RUSTGFX:canvas-fail\n");
    }
    print_str("RUSTGFX:canvas\n");

    canvas.draw_line(5, 12, 10, 15, 0x0000ff);
    canvas.fill_circle(8, 12, 1, 0xff0000);
    let polygon = [
        CanvasPoint { x: 12, y: 10 },
        CanvasPoint { x: 16, y: 10 },
        CanvasPoint { x: 14, y: 14 },
    ];
    let mut intersections = [0i32; 3];
    if canvas.fill_polygon(&polygon, &mut intersections, 0x00ffff).is_err() {
        return fail("RUSTGFX:polygon-fail\n");
    }
    canvas.draw_polygon(&[
        CanvasPoint { x: 23, y: 2 },
        CanvasPoint { x: 27, y: 2 },
        CanvasPoint { x: 27, y: 6 },
        CanvasPoint { x: 23, y: 6 },
    ], 0xff00ff);
    canvas.draw_ellipse(30, 5, 2, 1, 0xff00ff);
    canvas.set_pixel(20, 12, 0x0000ff);
    canvas.blend_pixel(20, 12, 0x80ff0000);
    canvas.set_pixel(21, 12, 0x0000ff);
    let alpha_sprite = [0x80ff0000u32];
    if canvas.blend_blit_rect(21, 12, &alpha_sprite, 1, 1, 1,
                              0, 0, 1, 1).is_err() {
        return fail("RUSTGFX:blend-blit-fail\n");
    }
    let padded_sprite = [
        0xabcdefu32, 0x223344, 0xdeadbeef,
        0x556677, 0x8899aa, 0xdeadbeef,
    ];
    if canvas.blit_rect(17, 10, &padded_sprite, 2, 2, 3,
                        0, 0, 2, 2).is_err() {
        return fail("RUSTGFX:blit-rect-fail\n");
    }
    let sprite = [0x11aa22u32, 0x223344, 0x445566, 0x667788];
    if canvas.blit_scaled(22, 10, 4, 4, &sprite, 2, 2, 2).is_err() {
        return fail("RUSTGFX:sprite-fail\n");
    }
    canvas.set_pixel(27, 11, 0x0000ff);
    if canvas.blend_blit_scaled(27, 10, 2, 2, &alpha_sprite, 1, 1, 1).is_err() ||
       canvas.draw_text_default(0, 8, "A", 0xffffffff).is_err() ||
       canvas.draw_text_default(8, 8, "\u{00E9}", 0xffff00ff).is_err() {
        return fail("RUSTGFX:blend-text-fail\n");
    }
    let coverage = [255u8];
    let custom_font = match BitmapFont::new(90, 1, 1, 1, 1, 1, 1, 1,
                                            &coverage, 0) {
        Ok(font) => font,
        Err(_) => return fail("RUSTGFX:font-init-fail\n"),
    };
    if canvas.draw_text(&custom_font, 31, 14, "Z", 0xffffffff).is_err() {
        return fail("RUSTGFX:custom-text-fail\n");
    }
    canvas.draw_circle(30, 11, 1, 0xffaa00);
    canvas.set_pixel(29, 12, 0x0000ff);
    canvas.blend_rect(29, 12, 1, 1, 0x8000ff00);
    let mut atomic_scratch: [u32; 0] = [];
    if canvas.present_atomic(win, 0, 0, &mut atomic_scratch).is_err() {
        return fail("RUSTGFX:atomic-present-fail\n");
    }
    if !canvas_pixel_matches(&win, 8, 12, 0xff0000) ||
       !canvas_pixel_matches(&win, 15, 11, 0x00ffff) ||
       !canvas_pixel_matches(&win, 20, 12, 0x80007f) ||
       !canvas_pixel_matches(&win, 21, 12, 0x80007f) ||
       !canvas_pixel_matches(&win, 18, 11, 0x8899aa) ||
       !canvas_pixel_matches(&win, 28, 5, 0xff00ff) ||
       !canvas_pixel_matches(&win, 23, 2, 0xff00ff) ||
       !canvas_pixel_matches(&win, 29, 11, 0xffaa00) ||
       !canvas_pixel_matches(&win, 29, 12, 0x00807f) ||
       !canvas_pixel_matches(&win, 31, 14, 0xffffff) ||
       !canvas_pixel_matches(&win, 23, 11, 0x11aa22) ||
       !canvas_pixel_matches(&win, 27, 11, 0x80007f) ||
       !canvas_pixel_matches(&win, 3, 8, 0xffffff) ||
       !canvas_pixel_matches(&win, 12, 8, 0xff00ff) ||
       !canvas_pixel_matches(&win, 8, 14, 0x0000ff) {
        return fail("RUSTGFX:advanced-fail\n");
    }
    let mut partial_scratch = [0u32; 27 * 6];
    if canvas.present_rect_atomic(win, 0, 40, 5, 10, 27, 6,
                                  &mut partial_scratch).is_err() {
        return fail("RUSTGFX:partial-atomic-fail\n");
    }
    if canvas.present_rect(win, 0, 30, 22, 10, 4, 4).is_err() {
        return fail("RUSTGFX:partial-present-fail\n");
    }
    let mut partial_readback = [0u32; 1];
    if win.read_pixels(3, 42, 1, 1, &mut partial_readback).is_err() ||
       partial_readback[0] != 0xff0000 {
        return fail("RUSTGFX:partial-readback-fail\n");
    }
    print_str("RUSTGFX:advanced\n");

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

    // Scalable TrueType text: load the test font, checked-initialize a
    // single-font chain, measure, draw onto a private canvas and verify ink.
    let font_bytes = match fs::File::open_read("/APPS/VERDANA.TTF") {
        Ok(mut f) => match f.read_to_end() {
            Ok(b) => b,
            Err(_) => return fail("RUSTGFX:ttf-load-fail\n"),
        },
        Err(_) => return fail("RUSTGFX:ttf-load-fail\n"),
    };
    if font_bytes.len() < 1000 || TtfChain::validate(&font_bytes, 0).is_err() {
        return fail("RUSTGFX:ttf-validate-fail\n");
    }
    let chain = match TtfChain::init(&[&font_bytes], 0, true) {
        Ok(c) => c,
        Err(_) => return fail("RUSTGFX:ttf-init-fail\n"),
    };
    if chain.measure(12.0, "Ttf7").unwrap_or(0) == 0 ||
       chain.line_height(12.0).unwrap_or(0) == 0 {
        return fail("RUSTGFX:ttf-measure-fail\n");
    }
    let mut ttf_pixels = [0u32; 64 * 20];
    let mut ttf_canvas = match Canvas::new(64, 20, &mut ttf_pixels) {
        Ok(c) => c,
        Err(_) => return fail("RUSTGFX:ttf-canvas-fail\n"),
    };
    ttf_canvas.clear(0);
    if ttf_canvas.draw_ttf_text(&chain, 1, 1, 12.0, "Ttf7", 0xffffffff).is_err() {
        return fail("RUSTGFX:ttf-draw-fail\n");
    }
    if ttf_canvas.present(win, 16, 42).is_err() {
        return fail("RUSTGFX:ttf-present-fail\n");
    }
    drop(ttf_canvas);
    let ink = ttf_pixels.iter().filter(|&&p| p != 0).count();
    if ink < 10 {
        return fail("RUSTGFX:ttf-ink-fail\n");
    }
    print_str("RUSTGFX:ttf\n");

    let _ = win.set_title("Rust Gemini 1.3");
    let _ = gemini::gui::beep(880);
    process::sleep_ms(30);
    let _ = gemini::gui::beep(0);
    print_str("RUSTGFX:done\n");
    0
}
