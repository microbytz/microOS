// rustfp.rs — FPU/SSE context-isolation test for Gemini OS.
// Two instances are launched concurrently; both compute the exact same f64
// sequence. If the kernel fails to FXSAVE/FXRSTOR around context switches,
// one process's XMM/x87 state bleeds into the other and the checksums diverge.
#![no_std]
#![no_main]
extern crate alloc;
extern crate gemini;

use alloc::vec::Vec;
use gemini::println;
use gemini::process;

// Newton sqrt — core has no f64::sqrt; 30 iterations converge to machine
// precision for the range used here.
fn sqrt(x: f64) -> f64 {
    if x <= 0.0 { return 0.0; }
    let mut g = x;
    for _ in 0..40 { g = 0.5 * (g + x / g); }
    g
}

#[no_mangle]
pub extern "C" fn main(_argc: i32, _argv: *const *const u8) -> i32 {
    let pid = process::pid();
    println!("FP{}: start", pid);

    // Long accumulation in SSE regs — enough iterations that the scheduler
    // preempts us many times mid-loop.
    let mut acc: f64 = 0.0;
    let mut q: f64 = 1.5;
    for i in 0..200000u32 {
        let x = (i as f64) * 0.001 + 0.5;
        acc += sqrt(x) * 1.0000003;
        q = q * 1.0000001 + 0.25 - (q * q) / (q + 3.0);
        if i % 50000 == 49999 {
            println!("FP{}: i={} acc={} q={}", pid, i + 1, acc, q);
        }
    }

    // Heap-allocated f64 vector — checks FP + allocator interplay.
    let mut v: Vec<f64> = Vec::new();
    let mut s: f64 = 0.0;
    for i in 0..1000u32 {
        let z = (i as f64) / 3.0;
        v.push(z * z);
        s += v[i as usize];
    }

    println!("FP{}: acc={} q={} s={}", pid, acc, q, s);
    println!("FP{}: done", pid);
    0
}
