// Rust test app for Gemini OS — built on the `gemini` crate.
// Exercises: println!, Vec/String/format! (alloc + GlobalAlloc),
// fs::File create/write/read, and process introspection.
#![no_std]
#![no_main]

extern crate alloc;
extern crate gemini;

use alloc::string::String;
use alloc::vec::Vec;
use gemini::println;
use gemini::fs::{self, File};
use gemini::process;

#[no_mangle]
pub extern "C" fn main(_argc: i32, _argv: *const *const u8) -> i32 {
    println!("RUST: hello from no_std Rust on Gemini OS!");
    println!("RUST: pid={}", process::pid());

    let mut v: Vec<i32> = Vec::new();
    for i in 1..=6 { v.push(i * i); }
    let mut s = String::from("RUST: squares=");
    for x in v.iter() { s.push_str(&alloc::format!("{} ", x)); }
    println!("{}", s);

    let n: i32 = v.iter().sum();
    println!("RUST: sum={} len={}", n, v.len());

    // fs round-trip through the crate's File wrapper
    match fs::write("/APPDATA/RUST.TXT", b"rust was here\n") {
        Ok(()) => println!("RUST: wrote /APPDATA/RUST.TXT"),
        Err(e) => println!("RUST: write failed ({})", e),
    }
    match fs::read_to_string("/APPDATA/RUST.TXT") {
        Ok(t) => println!("RUST: read back '{}'", t.trim_end()),
        Err(e) => println!("RUST: read failed ({})", e),
    }
    // File::write_all + read-back through the same O_RDWR handle
    match File::open("/APPDATA/RUST2.TXT", fs::O_RDWR | fs::O_CREAT | fs::O_TRUNC) {
        Ok(mut f) => {
            let _ = f.write_all(b"line1\nline2\n");
            let _ = f.seek_set(0);
            let mut buf = [0u8; 16];
            match f.read(&mut buf) {
                Ok(n) => println!("RUST: seek+read {} bytes '{}'",
                                  n, core::str::from_utf8(&buf[..n]).unwrap_or("?").trim_end()),
                Err(e) => println!("RUST: read err ({})", e),
            }
        }
        Err(e) => println!("RUST: create failed ({})", e),
    }

    println!("RUST: done");
    0
}
