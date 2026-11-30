// Rust socket test — exercises gemini::net::TcpStream against the QEMU
// hostfwd HTTP server (10.0.2.2:8000). Prints RSNET:-prefixed lines.
#![no_std]
#![no_main]

extern crate alloc;
extern crate gemini;

use alloc::string::String;
use gemini::println;
use gemini::net::{resolve, TcpStream};

#[no_mangle]
pub extern "C" fn main(_argc: i32, _argv: *const *const u8) -> i32 {
    println!("RSNET: dns lookup 10.0.2.2");
    match resolve("10.0.2.2") {
        Ok(ip) => {
            println!("RSNET: resolved -> {}.{}.{}.{}", ip[0], ip[1], ip[2], ip[3]);
            match TcpStream::connect(ip, 8000) {
                Ok(s) => {
                    println!("RSNET: connected");
                    let req = "GET /TASK.ELF HTTP/1.0\r\nHost: 10.0.2.2\r\n\r\n";
                    match s.write_all(req.as_bytes()) {
                        Ok(()) => println!("RSNET: sent {}", req.len()),
                        Err(e) => println!("RSNET: send err {}", e),
                    }
                    let mut buf = [0u8; 512];
                    match s.read(&mut buf) {
                        Ok(n) => {
                            let t = core::str::from_utf8(&buf[..n]).unwrap_or("?");
                            let first = t.lines().next().unwrap_or("");
                            println!("RSNET: recv {} first: {}", n, first);
                        }
                        Err(e) => println!("RSNET: recv err {}", e),
                    }
                    match s.peer_addr() {
                        Ok(a) => println!("RSNET: peer={}", a),
                        Err(e) => println!("RSNET: peer err {}", e),
                    }
                }
                Err(e) => println!("RSNET: connect err {}", e),
            }
        }
        Err(e) => println!("RSNET: dns err {}", e),
    }

    // String/heap sanity inside the socket app too
    let mut s = String::from("RSNET: done");
    s.push('!');
    println!("{}", s);
    0
}
