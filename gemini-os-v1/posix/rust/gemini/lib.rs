// gemini — Gemini OS runtime crate for no_std Rust apps.
//
// Thin idiomatic wrappers over the repo mini-libc (which itself wraps the
// Gemini syscall ABI). Provides:
//   - print!/println! macros (fd 1/2 writes)
//   - fs::File, read_to_string, write
//   - net::TcpStream / TcpListener / UdpSocket / resolve
//   - process::exit / pid / spawn / sleep_ms
//   - the #[global_allocator] (libc malloc), #[panic_handler], and the
//     freestanding linker stubs — linked into every app that depends on us.
//
// Conventions: sockets are nonblocking at the kernel level; the wrappers
// here poll EAGAIN/EINPROGRESS to offer blocking-style APIs, matching how
// DNA and the C tests drive them. Errors carry raw errno values.
#![no_std]
#![crate_name = "gemini"]

extern crate alloc;

use alloc::ffi::CString;
use core::fmt;

// ---------------------------------------------------------------------------
// libc externs
// ---------------------------------------------------------------------------
pub(crate) mod ffi {
    extern "C" {
        pub fn write(fd: i32, buf: *const u8, n: u32) -> i32;
        pub fn read(fd: i32, buf: *mut u8, n: u32) -> i32;
        pub fn open(path: *const u8, flags: i32) -> i32;
        pub fn close(fd: i32) -> i32;
        pub fn lseek(fd: i32, off: i32, whence: i32) -> i32;
        pub fn usleep(usec: u32) -> i32;
        pub fn getpid() -> i32;
        pub fn spawn(path: *const u8, args: *const u8) -> i32;
        pub fn exit(code: i32) -> !;
        pub fn socket(af: i32, ty: i32, proto: i32) -> i32;
        pub fn connect(fd: i32, sa: *const SockAddrIn, len: i32) -> i32;
        pub fn bind(fd: i32, sa: *const SockAddrIn, len: i32) -> i32;
        pub fn listen(fd: i32, backlog: i32) -> i32;
        pub fn accept(fd: i32, sa: *mut SockAddrIn, len: *mut u32) -> i32;
        pub fn send(fd: i32, buf: *const u8, len: i32, flags: i32) -> i32;
        pub fn recv(fd: i32, buf: *mut u8, len: i32, flags: i32) -> i32;
        pub fn sendto(fd: i32, buf: *const u8, len: i32, flags: i32,
                      sa: *const SockAddrIn, salen: i32) -> i32;
        pub fn recvfrom(fd: i32, buf: *mut u8, len: i32, flags: i32,
                        sa: *mut SockAddrIn, salen: *mut u32) -> i32;
        pub fn shutdown(fd: i32, how: i32) -> i32;
        pub fn getsockname(fd: i32, sa: *mut SockAddrIn, len: *mut u32) -> i32;
        pub fn getpeername(fd: i32, sa: *mut SockAddrIn, len: *mut u32) -> i32;
        pub fn gethostbyname(name: *const u8) -> *const Hostent;
        pub fn tls_wrap(fd: i32, hostname: *const u8) -> i32;
        pub static errno: i32;
    }

    #[repr(C)]
    pub struct SockAddrIn {
        pub sin_family: u16,
        pub sin_port: u16,      // network byte order
        pub sin_addr: u32,      // network byte order
        pub sin_zero: [u8; 8],
    }

    #[repr(C)]
    pub struct Hostent {
        pub h_name: *mut u8,
        pub h_aliases: *mut *mut u8,
        pub h_addrtype: i16,
        pub h_length: i16,
        pub h_addr_list: *mut *mut u8,
    }
}

// ---------------------------------------------------------------------------
// errors
// ---------------------------------------------------------------------------
#[derive(Clone, Copy)]
pub struct Errno(pub i32);
impl Errno {
    pub const AGAIN: i32 = 11;        // EAGAIN / EWOULDBLOCK
    pub const PIPE: i32 = 32;         // EPIPE
    pub const INPROGRESS: i32 = 115;  // EINPROGRESS
    pub const INVAL: i32 = 22;
    pub fn code(self) -> i32 { self.0 }
}
impl fmt::Display for Errno {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        write!(f, "errno {}", self.0)
    }
}
impl fmt::Debug for Errno {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        write!(f, "Errno({})", self.0)
    }
}
pub fn last_errno() -> i32 { unsafe { ffi::errno } }
fn err<T>() -> Result<T, Errno> { Err(Errno(last_errno())) }

fn cstr(s: &str) -> Result<CString, Errno> {
    CString::new(s).map_err(|_| Errno(Errno::INVAL))
}

// ---------------------------------------------------------------------------
// console output
// ---------------------------------------------------------------------------
pub fn print_str(s: &str) {
    unsafe { ffi::write(1, s.as_ptr(), s.len() as u32); }
}
pub fn eprint_str(s: &str) {
    unsafe { ffi::write(2, s.as_ptr(), s.len() as u32); }
}

struct Stdout;
struct Stderr;
impl fmt::Write for Stdout {
    fn write_str(&mut self, s: &str) -> fmt::Result { print_str(s); Ok(()) }
}
impl fmt::Write for Stderr {
    fn write_str(&mut self, s: &str) -> fmt::Result { eprint_str(s); Ok(()) }
}

pub fn _print(args: fmt::Arguments) {
    let mut o = Stdout;
    let _ = fmt::write(&mut o, args);
}
pub fn _eprint(args: fmt::Arguments) {
    let mut o = Stderr;
    let _ = fmt::write(&mut o, args);
}

#[macro_export]
macro_rules! print {
    ($($arg:tt)*) => { $crate::_print(format_args!($($arg)*)) };
}
#[macro_export]
macro_rules! println {
    ()            => { $crate::_print(format_args!("\n")) };
    ($($arg:tt)*) => { $crate::_print(format_args!("{}\n", format_args!($($arg)*))) };
}
#[macro_export]
macro_rules! eprint {
    ($($arg:tt)*) => { $crate::_eprint(format_args!($($arg)*)) };
}
#[macro_export]
macro_rules! eprintln {
    ()            => { $crate::_eprint(format_args!("\n")) };
    ($($arg:tt)*) => { $crate::_eprint(format_args!("{}\n", format_args!($($arg)*))) };
}

// ---------------------------------------------------------------------------
// process
// ---------------------------------------------------------------------------
pub mod process {
    use super::{cstr, err, ffi, Errno};

    pub fn exit(code: i32) -> ! { unsafe { ffi::exit(code) } }
    pub fn pid() -> i32 { unsafe { ffi::getpid() } }
    /// Sleep at least `ms` milliseconds (kernel tick granularity).
    pub fn sleep_ms(ms: u32) { unsafe { ffi::usleep(ms * 1000); } }
    /// Yield a scheduler tick — used by polling loops.
    pub fn yield_now() { unsafe { ffi::usleep(1); } }

    /// Spawn another /APPS binary (ELF or .GEXE path) — returns child pid.
    pub fn spawn(path: &str, args: &str) -> Result<i32, Errno> {
        let p = cstr(path)?;
        let a = cstr(args)?;
        let r = unsafe { ffi::spawn(p.as_ptr() as *const u8, a.as_ptr() as *const u8) };
        if r < 0 { err() } else { Ok(r) }
    }
}

// ---------------------------------------------------------------------------
// files
// ---------------------------------------------------------------------------
pub mod fs {
    use super::{cstr, err, ffi, Errno};
    use alloc::string::String;
    use alloc::vec::Vec;

    pub const O_RDONLY: i32 = 0;
    pub const O_WRONLY: i32 = 1;
    pub const O_RDWR: i32 = 2;
    pub const O_CREAT: i32 = 0x40;
    pub const O_EXCL: i32 = 0x80;
    pub const O_TRUNC: i32 = 0x200;
    pub const O_APPEND: i32 = 0x400;

    /// Owned file descriptor; closes on drop.
    pub struct File { fd: i32 }

    impl File {
        pub fn open(path: &str, flags: i32) -> Result<File, Errno> {
            let p = cstr(path)?;
            let r = unsafe { ffi::open(p.as_ptr() as *const u8, flags) };
            if r < 0 { err() } else { Ok(File { fd: r }) }
        }
        pub fn create(path: &str) -> Result<File, Errno> {
            File::open(path, O_WRONLY | O_CREAT | O_TRUNC)
        }
        pub fn open_read(path: &str) -> Result<File, Errno> {
            File::open(path, O_RDONLY)
        }
        pub fn fd(&self) -> i32 { self.fd }
        pub fn read(&mut self, buf: &mut [u8]) -> Result<usize, Errno> {
            let r = unsafe { ffi::read(self.fd, buf.as_mut_ptr(), buf.len() as u32) };
            if r < 0 { err() } else { Ok(r as usize) }
        }
        pub fn write(&mut self, buf: &[u8]) -> Result<usize, Errno> {
            let r = unsafe { ffi::write(self.fd, buf.as_ptr(), buf.len() as u32) };
            if r < 0 { err() } else { Ok(r as usize) }
        }
        pub fn write_all(&mut self, mut buf: &[u8]) -> Result<(), Errno> {
            while !buf.is_empty() {
                let n = self.write(buf)?;
                buf = &buf[n..];
            }
            Ok(())
        }
        pub fn read_to_end(&mut self) -> Result<Vec<u8>, Errno> {
            let mut out = Vec::new();
            let mut tmp = [0u8; 512];
            loop {
                let n = self.read(&mut tmp)?;
                if n == 0 { break; }
                out.extend_from_slice(&tmp[..n]);
            }
            Ok(out)
        }
        pub fn seek_set(&mut self, pos: i32) -> Result<i32, Errno> {
            let r = unsafe { ffi::lseek(self.fd, pos, 0) };
            if r < 0 { err() } else { Ok(r) }
        }
        pub fn seek_end(&mut self) -> Result<i32, Errno> {
            let r = unsafe { ffi::lseek(self.fd, 0, 2) };
            if r < 0 { err() } else { Ok(r) }
        }
    }

    impl Drop for File {
        fn drop(&mut self) { unsafe { ffi::close(self.fd); } }
    }

    pub fn read_to_string(path: &str) -> Result<String, Errno> {
        let mut f = File::open_read(path)?;
        let v = f.read_to_end()?;
        String::from_utf8(v).map_err(|_| Errno(Errno::INVAL))
    }

    pub fn write(path: &str, bytes: &[u8]) -> Result<(), Errno> {
        let mut f = File::create(path)?;
        f.write_all(bytes)
    }
}

// ---------------------------------------------------------------------------
// networking
// ---------------------------------------------------------------------------
pub mod net {
    use super::{cstr, err, ffi, last_errno, process, Errno};
    use alloc::vec::Vec;
    use core::mem::size_of;

    const AF_INET: i32 = 2;
    const SOCK_STREAM: i32 = 1;
    const SOCK_DGRAM: i32 = 2;
    const SHUT_RDWR: i32 = 2;

    /// IPv4 socket address (kernel sockaddr_in layout).
    pub struct SockAddr(ffi::SockAddrIn);

    impl SockAddr {
        pub fn new(ip: [u8; 4], port: u16) -> SockAddr {
            // sin_addr must hold network-order octets in memory — the kernel
            // copies the raw bytes and ntohl()s them. On LE that's the u32
            // whose value is from_le_bytes(ip).
            SockAddr(ffi::SockAddrIn {
                sin_family: AF_INET as u16,
                sin_port: port.to_be(),
                sin_addr: u32::from_le_bytes(ip),
                sin_zero: [0; 8],
            })
        }
        pub fn any(port: u16) -> SockAddr { SockAddr::new([0, 0, 0, 0], port) }
        pub fn ip(&self) -> [u8; 4] { self.0.sin_addr.to_le_bytes() }
        pub fn port(&self) -> u16 { u16::from_be(self.0.sin_port) }
    }

    impl core::fmt::Display for SockAddr {
        fn fmt(&self, f: &mut core::fmt::Formatter) -> core::fmt::Result {
            let ip = self.ip();
            write!(f, "{}.{}.{}.{}:{}", ip[0], ip[1], ip[2], ip[3], self.port())
        }
    }

    /// Resolve a hostname via the kernel DNS resolver (handles the async
    /// SYS_SOCK_DNS polling internally). IPv4 only. The hostent holds
    /// network-order octets like POSIX — to_le_bytes recovers them on LE.
    pub fn resolve(name: &str) -> Result<[u8; 4], Errno> {
        let n = cstr(name)?;
        let h = unsafe { ffi::gethostbyname(n.as_ptr() as *const u8) };
        if h.is_null() { return err(); }
        let list = unsafe { (*h).h_addr_list };
        if list.is_null() { return Err(Errno(Errno::INVAL)); }
        let a0 = unsafe { *list };
        if a0.is_null() { return Err(Errno(Errno::INVAL)); }
        Ok(unsafe { (*(a0 as *const u32)).to_le_bytes() })
    }

    fn sock(ty: i32) -> Result<i32, Errno> {
        let r = unsafe { ffi::socket(AF_INET, ty, 0) };
        if r < 0 { err() } else { Ok(r) }
    }
    fn close_fd(fd: i32) { unsafe { ffi::close(fd); } }

    /// Connected TCP socket. Kernel sockets are nonblocking; connect/read/
    /// write poll EAGAIN-EINPROGRESS so these APIs behave like blocking ones.
    pub struct TcpStream { fd: i32 }

    impl TcpStream {
        pub fn connect(ip: [u8; 4], port: u16) -> Result<TcpStream, Errno> {
            let fd = sock(SOCK_STREAM)?;
            let sa = SockAddr::new(ip, port);
            // Nonblocking connect polls EINPROGRESS — bounded so unreachable
            // hosts can't hang the app (kernel also reports refusal itself).
            for _ in 0..2000 {
                let r = unsafe {
                    ffi::connect(fd, &sa.0 as *const _, size_of::<ffi::SockAddrIn>() as i32)
                };
                if r == 0 { return Ok(TcpStream { fd }); }
                let e = last_errno();
                if e == Errno::INPROGRESS { process::yield_now(); continue; }
                close_fd(fd);
                return Err(Errno(e));
            }
            close_fd(fd);
            Err(Errno(Errno::INPROGRESS))
        }

        /// TLS over TCP: resolve + connect + BearSSL handshake via the kernel
        /// (SYS_SOCK_TLS_CONNECT). send/recv then run encrypted transparently.
        /// One TLS session exists system-wide — EBUSY if another is active.
        pub fn connect_tls(name: &str, port: u16) -> Result<TcpStream, Errno> {
            let n = cstr(name)?;
            let stream = TcpStream::connect_host(name, port)?;
            for _ in 0..3000 {
                let r = unsafe { ffi::tls_wrap(stream.fd, n.as_ptr() as *const u8) };
                if r == 0 { return Ok(stream); }
                let e = last_errno();
                if e == Errno::INPROGRESS { process::yield_now(); continue; }
                return Err(Errno(e));   // stream dropped → close(fd)
            }
            Err(Errno(Errno::INPROGRESS))
        }

        pub fn connect_host(name: &str, port: u16) -> Result<TcpStream, Errno> {
            let ip = resolve(name)?;
            TcpStream::connect(ip, port)
        }

        pub fn fd(&self) -> i32 { self.fd }

        /// Blocking read — retries EAGAIN until data, EOF (0) or error.
        pub fn read(&self, buf: &mut [u8]) -> Result<usize, Errno> {
            loop {
                let r = unsafe { ffi::recv(self.fd, buf.as_mut_ptr(), buf.len() as i32, 0) };
                if r >= 0 { return Ok(r as usize); }
                let e = last_errno();
                if e == Errno::AGAIN { process::yield_now(); continue; }
                return Err(Errno(e));
            }
        }

        /// Nonblocking single-attempt read. Ok(None) = would block.
        pub fn try_read(&self, buf: &mut [u8]) -> Result<Option<usize>, Errno> {
            let r = unsafe { ffi::recv(self.fd, buf.as_mut_ptr(), buf.len() as i32, 0) };
            if r >= 0 { return Ok(Some(r as usize)); }
            let e = last_errno();
            if e == Errno::AGAIN { return Ok(None); }
            Err(Errno(e))
        }

        pub fn write(&self, buf: &[u8]) -> Result<usize, Errno> {
            loop {
                let r = unsafe { ffi::send(self.fd, buf.as_ptr(), buf.len() as i32, 0) };
                if r >= 0 { return Ok(r as usize); }
                let e = last_errno();
                if e == Errno::AGAIN { process::yield_now(); continue; }
                return Err(Errno(e));
            }
        }

        pub fn write_all(&self, mut buf: &[u8]) -> Result<(), Errno> {
            while !buf.is_empty() {
                let n = self.write(buf)?;
                buf = &buf[n..];
            }
            Ok(())
        }

        pub fn read_to_end(&self) -> Result<Vec<u8>, Errno> {
            let mut out = Vec::new();
            let mut tmp = [0u8; 512];
            loop {
                let n = self.read(&mut tmp)?;
                if n == 0 { break; }
                out.extend_from_slice(&tmp[..n]);
            }
            Ok(out)
        }

        pub fn peer_addr(&self) -> Result<SockAddr, Errno> {
            let mut sa = ffi::SockAddrIn {
                sin_family: 0, sin_port: 0, sin_addr: 0, sin_zero: [0; 8],
            };
            let mut l = size_of::<ffi::SockAddrIn>() as u32;
            let r = unsafe { ffi::getpeername(self.fd, &mut sa, &mut l) };
            if r < 0 { err() } else { Ok(SockAddr(sa)) }
        }

        pub fn local_addr(&self) -> Result<SockAddr, Errno> {
            let mut sa = ffi::SockAddrIn {
                sin_family: 0, sin_port: 0, sin_addr: 0, sin_zero: [0; 8],
            };
            let mut l = size_of::<ffi::SockAddrIn>() as u32;
            let r = unsafe { ffi::getsockname(self.fd, &mut sa, &mut l) };
            if r < 0 { err() } else { Ok(SockAddr(sa)) }
        }

        pub fn shutdown(&self) -> Result<(), Errno> {
            let r = unsafe { ffi::shutdown(self.fd, SHUT_RDWR) };
            if r < 0 { err() } else { Ok(()) }
        }
    }

    impl Drop for TcpStream {
        fn drop(&mut self) { close_fd(self.fd); }
    }

    /// Bound TCP listener. accept() returns Err(EAGAIN)-shaped Result via
    /// try_accept; accept() polls.
    pub struct TcpListener { fd: i32 }

    impl TcpListener {
        pub fn bind(ip: [u8; 4], port: u16, backlog: i32) -> Result<TcpListener, Errno> {
            let fd = sock(SOCK_STREAM)?;
            let sa = SockAddr::new(ip, port);
            let r = unsafe {
                ffi::bind(fd, &sa.0 as *const _, size_of::<ffi::SockAddrIn>() as i32)
            };
            if r < 0 { close_fd(fd); return err(); }
            let r = unsafe { ffi::listen(fd, backlog) };
            if r < 0 { close_fd(fd); return err(); }
            Ok(TcpListener { fd })
        }

        /// Blocking accept — polls the pending queue.
        pub fn accept(&self) -> Result<(TcpStream, SockAddr), Errno> {
            loop {
                match self.try_accept()? {
                    Some(v) => return Ok(v),
                    None => process::yield_now(),
                }
            }
        }

        pub fn try_accept(&self) -> Result<Option<(TcpStream, SockAddr)>, Errno> {
            let mut sa = ffi::SockAddrIn {
                sin_family: 0, sin_port: 0, sin_addr: 0, sin_zero: [0; 8],
            };
            let mut l = size_of::<ffi::SockAddrIn>() as u32;
            let r = unsafe { ffi::accept(self.fd, &mut sa, &mut l) };
            if r >= 0 { return Ok(Some((TcpStream { fd: r }, SockAddr(sa)))); }
            let e = last_errno();
            if e == Errno::AGAIN { return Ok(None); }
            Err(Errno(e))
        }

        pub fn local_addr(&self) -> Result<SockAddr, Errno> {
            let mut sa = ffi::SockAddrIn {
                sin_family: 0, sin_port: 0, sin_addr: 0, sin_zero: [0; 8],
            };
            let mut l = size_of::<ffi::SockAddrIn>() as u32;
            let r = unsafe { ffi::getsockname(self.fd, &mut sa, &mut l) };
            if r < 0 { err() } else { Ok(SockAddr(sa)) }
        }
    }

    impl Drop for TcpListener {
        fn drop(&mut self) { close_fd(self.fd); }
    }

    /// Unbound or bound UDP socket.
    pub struct UdpSocket { fd: i32 }

    impl UdpSocket {
        pub fn bind(ip: [u8; 4], port: u16) -> Result<UdpSocket, Errno> {
            let fd = sock(SOCK_DGRAM)?;
            let sa = SockAddr::new(ip, port);
            let r = unsafe {
                ffi::bind(fd, &sa.0 as *const _, size_of::<ffi::SockAddrIn>() as i32)
            };
            if r < 0 { close_fd(fd); return err(); }
            Ok(UdpSocket { fd })
        }
        pub fn send_to(&self, buf: &[u8], ip: [u8; 4], port: u16) -> Result<usize, Errno> {
            let sa = SockAddr::new(ip, port);
            loop {
                let r = unsafe {
                    ffi::sendto(self.fd, buf.as_ptr(), buf.len() as i32, 0,
                                &sa.0 as *const _, size_of::<ffi::SockAddrIn>() as i32)
                };
                if r >= 0 { return Ok(r as usize); }
                let e = last_errno();
                if e == Errno::AGAIN { process::yield_now(); continue; }
                return Err(Errno(e));
            }
        }
        /// Blocking receive — returns (bytes, sender).
        pub fn recv_from(&self, buf: &mut [u8]) -> Result<(usize, SockAddr), Errno> {
            let mut sa = ffi::SockAddrIn {
                sin_family: 0, sin_port: 0, sin_addr: 0, sin_zero: [0; 8],
            };
            let mut l = size_of::<ffi::SockAddrIn>() as u32;
            loop {
                let r = unsafe {
                    ffi::recvfrom(self.fd, buf.as_mut_ptr(), buf.len() as i32, 0,
                                  &mut sa, &mut l)
                };
                if r >= 0 { return Ok((r as usize, SockAddr(sa))); }
                let e = last_errno();
                if e == Errno::AGAIN { process::yield_now(); continue; }
                return Err(Errno(e));
            }
        }
        pub fn try_recv_from(&self, buf: &mut [u8]) -> Result<Option<(usize, SockAddr)>, Errno> {
            let mut sa = ffi::SockAddrIn {
                sin_family: 0, sin_port: 0, sin_addr: 0, sin_zero: [0; 8],
            };
            let mut l = size_of::<ffi::SockAddrIn>() as u32;
            let r = unsafe {
                ffi::recvfrom(self.fd, buf.as_mut_ptr(), buf.len() as i32, 0,
                              &mut sa, &mut l)
            };
            if r >= 0 { return Ok(Some((r as usize, SockAddr(sa)))); }
            let e = last_errno();
            if e == Errno::AGAIN { return Ok(None); }
            Err(Errno(e))
        }
    }

    impl Drop for UdpSocket {
        fn drop(&mut self) { close_fd(self.fd); }
    }
}

// ---------------------------------------------------------------------------
// gui — thin no_std window/canvas wrappers over the Gemini syscall ABI
// ---------------------------------------------------------------------------
#[allow(dead_code)]
pub mod abi {
    include!("abi_generated.rs");
}

pub mod gui {
    use super::{cstr, Errno};
    use super::abi;
    use core::arch::asm;

    pub use super::abi::{EVT_KEY, EVT_MOUSE_CLICK, EVT_RESIZE, EVT_MOUSE_DOWN,
                         EVT_MOUSE_UP, EVT_MOUSE_MOVE, EVT_MOUSE_DBLCLK};
    pub use super::abi::{WIN_MINIMIZE, WIN_MAXIMIZE, WIN_RESTORE,
                         WIN_SET_GEOMETRY, WIN_HIDE};

    #[repr(C)]
    #[derive(Clone, Copy, Debug, Default)]
    pub struct Event {
        pub kind: u32,
        pub d0: u32,
        pub d1: u32,
        pub d2: u32,
    }

    #[derive(Clone, Copy)]
    pub struct Window {
        raw: u32,
    }

    #[repr(C)]
    struct NativeCanvasView {
        width: u32,
        height: u32,
        stride: u32,
        pixels: *mut u32,
        capacity_pixels: usize,
    }

    #[repr(C)]
    struct NativeCanvasRequest {
        op: u32,
        a: [i32; 8],
        u: [u32; 8],
        source: *const u32,
        source_width: u32,
        source_height: u32,
        source_stride: u32,
        source_capacity: usize,
        points: *const CanvasPoint,
        point_count: usize,
        intersections: *mut i32,
        intersection_capacity: usize,
        font: *const NativeBitmapFont,
        text: *const u8,
        text_length: usize,
        color: u32,
        window: *mut core::ffi::c_void,
        present_scratch: *mut u32,
        present_scratch_capacity: usize,
    }

    #[repr(C)]
    struct NativeBitmapFont {
        first_char: u32,
        glyph_count: u32,
        glyph_width: u32,
        glyph_height: u32,
        advance_x: u32,
        line_height: u32,
        row_stride_bytes: u32,
        glyph_stride_bytes: u32,
        data: *const u8,
        data_capacity: usize,
        format: u32,
    }

    unsafe extern "C" {
        fn gk_canvas_bridge_dispatch(
            canvas: *mut NativeCanvasView,
            request: *const NativeCanvasRequest,
        ) -> i32;
        fn gk_ttf_validate(data: *const u8, data_size: usize,
                           font_index: u32) -> i32;
        fn gk_ttf_init_index(font: *mut TtfFontRaw, data: *const u8,
                             data_size: usize, font_index: u32) -> i32;
        fn gk_ttf_init_index_checked(font: *mut TtfFontRaw, data: *const u8,
                                     data_size: usize, font_index: u32) -> i32;
        fn gk_ttf_line_height(font: *const TtfFontRaw, pixel_height: f32,
                              line_height: *mut u32) -> i32;
        fn gk_ttf_measure_text_chain_utf8(
            fonts: *const TtfFontRaw, font_count: u32, pixel_height: f32,
            text: *const u8, text_length: usize, width: *mut u32) -> i32;
        fn gk_canvas_draw_ttf_text_chain_utf8(
            canvas: *mut NativeCanvasView, fonts: *const TtfFontRaw,
            font_count: u32, x: i32, y: i32, pixel_height: f32,
            text: *const u8, text_length: usize, color_argb: u32) -> i32;
        fn gk_ttf_cache_clear();
    }

    // Scalable TrueType text — mirrors sdk/include/gemini/truetype.h.
    // Handles are caller-owned value storage (48 machine words) that need no
    // destroy; the font bytes must outlive every handle initialized from
    // them, which the lifetime parameter on TtfChain enforces. The checked
    // initializer validates untrusted font bytes before parsing and is the
    // recommended default. Cache keys are initialization counters rather
    // than addresses, so moving handle storage is safe.
    pub const TTF_STORAGE_WORDS: usize = 48;
    pub const TTF_MAX_FONTS: usize = 16;

    #[repr(C)]
    pub struct TtfFontRaw {
        pub opaque: [usize; TTF_STORAGE_WORDS],
    }

    pub struct TtfChain<'a> {
        fonts: alloc::vec::Vec<TtfFontRaw>,
        _data: core::marker::PhantomData<&'a [u8]>,
    }

    fn ttf_result(rc: i32) -> Result<(), Errno> {
        if rc < 0 { Err(Errno(-rc)) } else { Ok(()) }
    }

    impl<'a> TtfChain<'a> {
        // Validate font bytes without initializing a handle. font_index is
        // zero for ordinary single-font files.
        pub fn validate(data: &[u8], font_index: u32) -> Result<(), Errno> {
            if data.is_empty() { return Err(Errno(Errno::INVAL)); }
            let rc = unsafe { gk_ttf_validate(data.as_ptr(), data.len(), font_index) };
            ttf_result(rc)
        }

        // Initialize one handle per font byte slice as a contiguous fallback
        // chain of 1..16 fonts (a single font is a chain of one). With
        // checked=true every font is validated before parsing; use it for
        // downloaded or user-supplied fonts.
        pub fn init(datas: &[&'a [u8]], font_index: u32,
                    checked: bool) -> Result<TtfChain<'a>, Errno> {
            if datas.is_empty() || datas.len() > TTF_MAX_FONTS {
                return Err(Errno(Errno::INVAL));
            }
            let mut fonts: alloc::vec::Vec<TtfFontRaw> =
                alloc::vec::Vec::with_capacity(datas.len());
            for data in datas {
                if data.is_empty() { return Err(Errno(Errno::INVAL)); }
                fonts.push(TtfFontRaw { opaque: [0usize; TTF_STORAGE_WORDS] });
                let slot: *mut TtfFontRaw = fonts.last_mut().unwrap();
                let rc = unsafe {
                    if checked {
                        gk_ttf_init_index_checked(slot, data.as_ptr(),
                                                  data.len(), font_index)
                    } else {
                        gk_ttf_init_index(slot, data.as_ptr(),
                                          data.len(), font_index)
                    }
                };
                if rc != 0 { return Err(Errno(-rc)); }
            }
            Ok(TtfChain { fonts, _data: core::marker::PhantomData })
        }

        pub fn len(&self) -> usize { self.fonts.len() }

        // Scaled typographic line advance in whole pixels for the first font.
        pub fn line_height(&self, pixel_height: f32) -> Result<u32, Errno> {
            if self.fonts.is_empty() { return Err(Errno(Errno::INVAL)); }
            let mut out: u32 = 0;
            let rc = unsafe {
                gk_ttf_line_height(self.fonts.as_ptr(), pixel_height, &mut out)
            };
            if rc < 0 { Err(Errno(-rc)) } else { Ok(out) }
        }

        // Maximum horizontal advance of UTF-8 text in whole pixels, using
        // the chain's shaping and fallback rules.
        pub fn measure(&self, pixel_height: f32, text: &str) -> Result<u32, Errno> {
            if self.fonts.is_empty() { return Err(Errno(Errno::INVAL)); }
            let mut out: u32 = 0;
            let rc = unsafe {
                gk_ttf_measure_text_chain_utf8(
                    self.fonts.as_ptr(), self.fonts.len() as u32, pixel_height,
                    text.as_ptr(), text.len(), &mut out)
            };
            if rc < 0 { Err(Errno(-rc)) } else { Ok(out) }
        }
    }

    // Release the process-global glyph and shaped-layout caches. Optional;
    // the caches are bounded.
    pub fn ttf_cache_clear() {
        unsafe { gk_ttf_cache_clear() }
    }

    const OP_CLEAR: u32 = 1;
    const OP_SET_PIXEL: u32 = 2;
    const OP_FILL_RECT: u32 = 3;
    const OP_DRAW_RECT: u32 = 4;
    const OP_DRAW_LINE: u32 = 5;
    const OP_FILL_ELLIPSE: u32 = 6;
    const OP_DRAW_ELLIPSE: u32 = 7;
    const OP_DRAW_POLYGON: u32 = 8;
    const OP_FILL_POLYGON: u32 = 9;
    const OP_BLEND_PIXEL: u32 = 10;
    const OP_BLEND_RECT: u32 = 11;
    const OP_BLIT_RECT: u32 = 12;
    const OP_BLEND_BLIT_RECT: u32 = 13;
    const OP_BLIT_SCALED: u32 = 14;
    const OP_BLEND_BLIT_SCALED: u32 = 15;
    const OP_DRAW_TEXT: u32 = 16;
    const OP_DRAW_TEXT_DEFAULT: u32 = 17;
    const OP_PRESENT: u32 = 18;
    const OP_PRESENT_RECT: u32 = 19;
    const OP_PRESENT_ATOMIC: u32 = 20;
    const OP_PRESENT_RECT_ATOMIC: u32 = 21;

    #[repr(C)]
    #[derive(Clone, Copy)]
    pub struct CanvasPoint {
        pub x: i32,
        pub y: i32,
    }

    pub struct BitmapFont<'a> {
        raw: NativeBitmapFont,
        _data: core::marker::PhantomData<&'a [u8]>,
    }

    impl<'a> BitmapFont<'a> {
        #[allow(clippy::too_many_arguments)]
        pub fn new(first_char: u32, glyph_count: u32, glyph_width: u32,
                   glyph_height: u32, advance_x: u32, line_height: u32,
                   row_stride_bytes: u32, glyph_stride_bytes: u32,
                   data: &'a [u8], format: u32) -> Result<Self, Errno> {
            let raw = NativeBitmapFont {
                first_char, glyph_count, glyph_width, glyph_height, advance_x,
                line_height, row_stride_bytes, glyph_stride_bytes,
                data: data.as_ptr(), data_capacity: data.len(), format,
            };
            Ok(Self { raw, _data: core::marker::PhantomData })
        }
    }

    pub struct Canvas<'a> {
        width: u32,
        height: u32,
        pixels: &'a mut [u32],
    }

    fn syscall5(num: u32, a1: u32, a2: u32, a3: u32, a4: u32, a5: u32) -> u32 {
        let ret: u32;
        unsafe {
            asm!(
                "push esi",
                "push edi",
                "push eax",
                "mov eax, {a5}",
                "push eax",
                "mov eax, {a4}",
                "mov esi, eax",
                "pop edi",
                "pop eax",
                "int 0x80",
                "pop edi",
                "pop esi",
                a4 = in(reg) a4,
                a5 = in(reg) a5,
                inlateout("eax") num => ret,
                in("ebx") a1,
                in("ecx") a2,
                in("edx") a3,
            );
        }
        ret
    }

    fn ptr32<T>(ptr: *const T) -> u32 { ptr as usize as u32 }
    fn ptr32_mut<T>(ptr: *mut T) -> u32 { ptr as usize as u32 }
    fn pack_wh(width: u32, height: u32) -> u32 {
        ((width & 0xffff) << 16) | (height & 0xffff)
    }
    fn status(code: u32) -> Result<(), Errno> {
        let signed = code as i32;
        if signed < 0 { Err(Errno(-signed)) } else { Ok(()) }
    }

    impl Window {
        /// Create using the kernel-compatible outer window dimensions.
        pub fn create(x: i32, y: i32, width: u32, height: u32, title: &str) -> Result<Window, Errno> {
            let title = cstr(title)?;
            let raw = syscall5(abi::SYS_GUI_WIN_CREATE, x as u32, y as u32,
                               pack_wh(width, height), ptr32(title.as_ptr()), 0);
            if raw == 0 { Err(Errno(Errno::INVAL)) } else { Ok(Window { raw }) }
        }

        /// Create a window whose drawable content area is width x height.
        pub fn create_content(x: i32, y: i32, width: u32, height: u32,
                              title: &str) -> Result<Window, Errno> {
            let outer_w = width.checked_add(2 * abi::WIN_BORDER_THICKNESS)
                .ok_or(Errno(Errno::INVAL))?;
            let outer_h = height.checked_add(abi::WIN_TITLE_BAR_HEIGHT + 2 * abi::WIN_BORDER_THICKNESS)
                .ok_or(Errno(Errno::INVAL))?;
            Window::create(x, y, outer_w, outer_h, title)
        }

        pub fn raw(self) -> u32 { self.raw }

        pub fn fill_rect(self, x: i32, y: i32, width: u32, height: u32,
                         color: u32) -> Result<(), Errno> {
            status(syscall5(abi::SYS_GUI_FILL_RECT, self.raw, x as u32, y as u32,
                            pack_wh(width, height), color))
        }

        pub fn draw_string(self, x: i32, y: i32, text: &str, color: u32) -> Result<(), Errno> {
            let text = cstr(text)?;
            status(syscall5(abi::SYS_GUI_DRAW_STRING, self.raw, x as u32, y as u32,
                            ptr32(text.as_ptr()), color))
        }

        pub fn set_pixel(self, x: i32, y: i32, color: u32) -> Result<(), Errno> {
            status(syscall5(abi::SYS_GUI_SET_PIXEL, self.raw, x as u32, y as u32,
                            0, color))
        }

        pub fn blit(self, x: i32, y: i32, width: u32, height: u32,
                    pixels: &[u32]) -> Result<(), Errno> {
            let needed = (width as usize).checked_mul(height as usize)
                .ok_or(Errno(Errno::INVAL))?;
            if pixels.len() < needed { return Err(Errno(Errno::INVAL)); }
            status(syscall5(abi::SYS_GUI_BLIT, self.raw, x as u32, y as u32,
                            pack_wh(width, height), ptr32(pixels.as_ptr())))
        }

        pub fn read_pixels(self, x: i32, y: i32, width: u32, height: u32,
                           pixels: &mut [u32]) -> Result<(), Errno> {
            let needed = (width as usize).checked_mul(height as usize)
                .ok_or(Errno(Errno::INVAL))?;
            if pixels.len() < needed { return Err(Errno(Errno::INVAL)); }
            status(syscall5(abi::SYS_GUI_READ, self.raw, x as u32, y as u32,
                            pack_wh(width, height), ptr32_mut(pixels.as_mut_ptr())))
        }

        pub fn poll_event(self) -> Result<Option<Event>, Errno> {
            let mut ev = Event::default();
            let rc = syscall5(abi::SYS_INPUT_POLL, self.raw, ptr32_mut(&mut ev), 0, 0, 0) as i32;
            if rc < 0 { return Err(Errno(-rc)); }
            Ok(if rc == 1 { Some(ev) } else { None })
        }

        pub fn set_title(self, title: &str) -> Result<(), Errno> {
            let title = cstr(title)?;
            status(syscall5(abi::SYS_GUI_SET_TITLE, self.raw, ptr32(title.as_ptr()), 0, 0, 0))
        }

        pub fn state(self, operation: u32) -> Result<(), Errno> {
            status(syscall5(abi::SYS_GUI_WIN_STATE, self.raw, operation, 0, 0, 0))
        }

        pub fn set_geometry(self, x: i32, y: i32, width: u32, height: u32) -> Result<(), Errno> {
            let xy = (((y as u16) as u32) << 16) | ((x as u16) as u32);
            status(syscall5(abi::SYS_GUI_WIN_STATE, self.raw, abi::WIN_SET_GEOMETRY,
                            xy, pack_wh(width, height), 0))
        }

        pub fn set_content_geometry(self, x: i32, y: i32, width: u32, height: u32) -> Result<(), Errno> {
            let outer_w = width.checked_add(2 * abi::WIN_BORDER_THICKNESS)
                .ok_or(Errno(Errno::INVAL))?;
            let outer_h = height.checked_add(abi::WIN_TITLE_BAR_HEIGHT + 2 * abi::WIN_BORDER_THICKNESS)
                .ok_or(Errno(Errno::INVAL))?;
            self.set_geometry(x, y, outer_w, outer_h)
        }

        pub fn minimize(self) -> Result<(), Errno> { self.state(abi::WIN_MINIMIZE) }
        pub fn maximize(self) -> Result<(), Errno> { self.state(abi::WIN_MAXIMIZE) }
        pub fn restore(self) -> Result<(), Errno> { self.state(abi::WIN_RESTORE) }
        pub fn hide(self) -> Result<(), Errno> { self.state(abi::WIN_HIDE) }
    }

    impl<'a> Canvas<'a> {
        pub fn new(width: u32, height: u32,
                   pixels: &'a mut [u32]) -> Result<Canvas<'a>, Errno> {
            if width == 0 || height == 0 || width > 0xffff || height > 0xffff {
                return Err(Errno(Errno::INVAL));
            }
            let needed = (width as usize).checked_mul(height as usize)
                .ok_or(Errno(Errno::INVAL))?;
            if needed > abi::GUI_MAX_BLIT_PIXELS as usize || pixels.len() < needed {
                return Err(Errno(Errno::INVAL));
            }
            Ok(Canvas { width, height, pixels: &mut pixels[..needed] })
        }

        fn dispatch(&mut self, request: &NativeCanvasRequest) -> Result<(), Errno> {
            let mut view = NativeCanvasView {
                width: self.width,
                height: self.height,
                stride: self.width,
                pixels: self.pixels.as_mut_ptr(),
                capacity_pixels: self.pixels.len(),
            };
            let rc = unsafe {
                gk_canvas_bridge_dispatch(&mut view, request)
            };
            if rc < 0 { Err(Errno(-rc)) } else { Ok(()) }
        }

        fn request(op: u32, color: u32) -> NativeCanvasRequest {
            NativeCanvasRequest {
                op, a: [0; 8], u: [0; 8],
                source: core::ptr::null(), source_width: 0,
                source_height: 0, source_stride: 0, source_capacity: 0,
                points: core::ptr::null(), point_count: 0,
                intersections: core::ptr::null_mut(), intersection_capacity: 0,
                font: core::ptr::null(), text: core::ptr::null(),
                text_length: 0, color, window: core::ptr::null_mut(),
                present_scratch: core::ptr::null_mut(),
                present_scratch_capacity: 0,
            }
        }

        // Alpha-blend shaped UTF-8 text from a TrueType chain onto the
        // canvas. x,y are the top-left corner of the first typographic line
        // box; color is ARGB.
        pub fn draw_ttf_text(&mut self, chain: &TtfChain, x: i32, y: i32,
                             pixel_height: f32, text: &str,
                             color_argb: u32) -> Result<(), Errno> {
            if chain.fonts.is_empty() { return Err(Errno(Errno::INVAL)); }
            let mut view = NativeCanvasView {
                width: self.width,
                height: self.height,
                stride: self.width,
                pixels: self.pixels.as_mut_ptr(),
                capacity_pixels: self.pixels.len(),
            };
            let rc = unsafe {
                gk_canvas_draw_ttf_text_chain_utf8(
                    &mut view, chain.fonts.as_ptr(), chain.fonts.len() as u32,
                    x, y, pixel_height, text.as_ptr(), text.len(), color_argb)
            };
            ttf_result(rc)
        }

        pub fn clear(&mut self, color: u32) {
            let request = Self::request(OP_CLEAR, color);
            let _ = self.dispatch(&request);
        }

        pub fn set_pixel(&mut self, x: i32, y: i32, color: u32) {
            let mut request = Self::request(OP_SET_PIXEL, color);
            request.a[0] = x;
            request.a[1] = y;
            let _ = self.dispatch(&request);
        }

        pub fn fill_rect(&mut self, x: i32, y: i32, width: u32,
                         height: u32, color: u32) {
            let mut request = Self::request(OP_FILL_RECT, color);
            request.a[0] = x;
            request.a[1] = y;
            request.u[0] = width;
            request.u[1] = height;
            let _ = self.dispatch(&request);
        }

        pub fn draw_rect(&mut self, x: i32, y: i32, width: u32,
                         height: u32, color: u32) {
            let mut request = Self::request(OP_DRAW_RECT, color);
            request.a[0] = x;
            request.a[1] = y;
            request.u[0] = width;
            request.u[1] = height;
            let _ = self.dispatch(&request);
        }

        pub fn draw_line(&mut self, x0: i32, y0: i32, x1: i32,
                         y1: i32, color: u32) {
            let mut request = Self::request(OP_DRAW_LINE, color);
            request.a[..4].copy_from_slice(&[x0, y0, x1, y1]);
            let _ = self.dispatch(&request);
        }

        pub fn fill_ellipse(&mut self, cx: i32, cy: i32, rx: u32,
                            ry: u32, color: u32) {
            let mut request = Self::request(OP_FILL_ELLIPSE, color);
            request.a[0] = cx;
            request.a[1] = cy;
            request.u[0] = rx;
            request.u[1] = ry;
            let _ = self.dispatch(&request);
        }

        pub fn draw_ellipse(&mut self, cx: i32, cy: i32, rx: u32,
                            ry: u32, color: u32) {
            let mut request = Self::request(OP_DRAW_ELLIPSE, color);
            request.a[0] = cx;
            request.a[1] = cy;
            request.u[0] = rx;
            request.u[1] = ry;
            let _ = self.dispatch(&request);
        }

        pub fn fill_circle(&mut self, cx: i32, cy: i32, radius: u32,
                           color: u32) {
            self.fill_ellipse(cx, cy, radius, radius, color);
        }

        pub fn draw_circle(&mut self, cx: i32, cy: i32, radius: u32,
                           color: u32) {
            self.draw_ellipse(cx, cy, radius, radius, color);
        }

        pub fn draw_polygon(&mut self, points: &[CanvasPoint], color: u32) {
            let mut request = Self::request(OP_DRAW_POLYGON, color);
            request.points = points.as_ptr();
            request.point_count = points.len();
            let _ = self.dispatch(&request);
        }

        pub fn fill_polygon(&mut self, points: &[CanvasPoint],
                            intersections: &mut [i32],
                            color: u32) -> Result<(), Errno> {
            let mut request = Self::request(OP_FILL_POLYGON, color);
            request.points = points.as_ptr();
            request.point_count = points.len();
            request.intersections = intersections.as_mut_ptr();
            request.intersection_capacity = intersections.len();
            self.dispatch(&request)
        }

        pub fn blend_pixel(&mut self, x: i32, y: i32, argb: u32) {
            let mut request = Self::request(OP_BLEND_PIXEL, argb);
            request.a[0] = x;
            request.a[1] = y;
            let _ = self.dispatch(&request);
        }

        pub fn blend_rect(&mut self, x: i32, y: i32, width: u32,
                          height: u32, argb: u32) {
            let mut request = Self::request(OP_BLEND_RECT, argb);
            request.a[0] = x;
            request.a[1] = y;
            request.u[0] = width;
            request.u[1] = height;
            let _ = self.dispatch(&request);
        }

        fn sprite_request(op: u32, dst_x: i32, dst_y: i32,
                          source: &[u32], source_width: u32,
                          source_height: u32, source_stride: u32,
                          color: u32) -> NativeCanvasRequest {
            let mut request = Self::request(op, color);
            request.a[0] = dst_x;
            request.a[1] = dst_y;
            request.source = source.as_ptr();
            request.source_width = source_width;
            request.source_height = source_height;
            request.source_stride = source_stride;
            request.source_capacity = source.len();
            request
        }

        pub fn blit_rect(&mut self, dst_x: i32, dst_y: i32,
                         source: &[u32], source_width: u32,
                         source_height: u32, source_stride: u32,
                         src_x: i32, src_y: i32, width: u32,
                         height: u32) -> Result<(), Errno> {
            let mut request = Self::sprite_request(
                OP_BLIT_RECT, dst_x, dst_y, source, source_width,
                source_height, source_stride, 0);
            request.a[2] = src_x;
            request.a[3] = src_y;
            request.u[0] = width;
            request.u[1] = height;
            self.dispatch(&request)
        }

        pub fn blend_blit_rect(&mut self, dst_x: i32, dst_y: i32,
                               source: &[u32], source_width: u32,
                               source_height: u32, source_stride: u32,
                               src_x: i32, src_y: i32, width: u32,
                               height: u32) -> Result<(), Errno> {
            let mut request = Self::sprite_request(
                OP_BLEND_BLIT_RECT, dst_x, dst_y, source, source_width,
                source_height, source_stride, 0);
            request.a[2] = src_x;
            request.a[3] = src_y;
            request.u[0] = width;
            request.u[1] = height;
            self.dispatch(&request)
        }

        pub fn blit_scaled(&mut self, dst_x: i32, dst_y: i32,
                           dst_width: u32, dst_height: u32,
                           source: &[u32], source_width: u32,
                           source_height: u32, source_stride: u32)
                           -> Result<(), Errno> {
            let mut request = Self::sprite_request(
                OP_BLIT_SCALED, dst_x, dst_y, source, source_width,
                source_height, source_stride, 0);
            request.u[0] = dst_width;
            request.u[1] = dst_height;
            self.dispatch(&request)
        }

        pub fn blend_blit_scaled(&mut self, dst_x: i32, dst_y: i32,
                                 dst_width: u32, dst_height: u32,
                                 source: &[u32], source_width: u32,
                                 source_height: u32, source_stride: u32)
                                 -> Result<(), Errno> {
            let mut request = Self::sprite_request(
                OP_BLEND_BLIT_SCALED, dst_x, dst_y, source, source_width,
                source_height, source_stride, 0);
            request.u[0] = dst_width;
            request.u[1] = dst_height;
            self.dispatch(&request)
        }

        pub fn draw_text(&mut self, font: &BitmapFont, x: i32, y: i32,
                         text: &str, color_argb: u32) -> Result<(), Errno> {
            let mut request = Self::request(OP_DRAW_TEXT, color_argb);
            request.a[0] = x;
            request.a[1] = y;
            request.font = &font.raw;
            request.text = text.as_ptr();
            request.text_length = text.len();
            self.dispatch(&request)
        }

        pub fn draw_text_default(&mut self, x: i32, y: i32, text: &str,
                                 color_argb: u32) -> Result<(), Errno> {
            let mut request = Self::request(OP_DRAW_TEXT_DEFAULT, color_argb);
            request.a[0] = x;
            request.a[1] = y;
            request.text = text.as_ptr();
            request.text_length = text.len();
            self.dispatch(&request)
        }

        pub fn present_rect(&mut self, window: Window, dst_x: i32,
                            dst_y: i32, src_x: i32, src_y: i32,
                            width: u32, height: u32) -> Result<(), Errno> {
            let mut request = Self::request(OP_PRESENT_RECT, 0);
            request.a[..4].copy_from_slice(&[dst_x, dst_y, src_x, src_y]);
            request.u[0] = width;
            request.u[1] = height;
            request.window = window.raw as usize as *mut core::ffi::c_void;
            self.dispatch(&request)
        }

        pub fn present_rect_atomic(&mut self, window: Window, dst_x: i32,
                                   dst_y: i32, src_x: i32, src_y: i32,
                                   width: u32, height: u32,
                                   scratch: &mut [u32]) -> Result<(), Errno> {
            let mut request = Self::request(OP_PRESENT_RECT_ATOMIC, 0);
            request.a[..4].copy_from_slice(&[dst_x, dst_y, src_x, src_y]);
            request.u[0] = width;
            request.u[1] = height;
            request.window = window.raw as usize as *mut core::ffi::c_void;
            request.present_scratch = scratch.as_mut_ptr();
            request.present_scratch_capacity = scratch.len();
            self.dispatch(&request)
        }

        pub fn present(&self, window: Window, x: i32, y: i32) -> Result<(), Errno> {
            let mut view = NativeCanvasView {
                width: self.width,
                height: self.height,
                stride: self.width,
                pixels: self.pixels.as_ptr() as *mut u32,
                capacity_pixels: self.pixels.len(),
            };
            let mut request = Self::request(OP_PRESENT, 0);
            request.a[0] = x;
            request.a[1] = y;
            request.window = window.raw as usize as *mut core::ffi::c_void;
            let rc = unsafe { gk_canvas_bridge_dispatch(&mut view, &request) };
            if rc < 0 { Err(Errno(-rc)) } else { Ok(()) }
        }

        pub fn present_atomic(&mut self, window: Window, x: i32, y: i32,
                              scratch: &mut [u32]) -> Result<(), Errno> {
            let mut request = Self::request(OP_PRESENT_ATOMIC, 0);
            request.a[0] = x;
            request.a[1] = y;
            request.window = window.raw as usize as *mut core::ffi::c_void;
            request.present_scratch = scratch.as_mut_ptr();
            request.present_scratch_capacity = scratch.len();
            self.dispatch(&request)
        }
    }

    pub fn ticks() -> u32 { syscall5(abi::SYS_GET_TICKS, 0, 0, 0, 0, 0) }

    pub fn beep(freq_hz: u32) -> Result<(), Errno> {
        status(syscall5(abi::SYS_SPEAKER_BEEP, freq_hz, 0, 0, 0, 0))
    }
}

// ---------------------------------------------------------------------------
// freestanding glue — linked into every app via the rlib
// ---------------------------------------------------------------------------
use core::alloc::{GlobalAlloc, Layout};
use core::panic::PanicInfo;

extern "C" {
    fn malloc(n: usize) -> *mut u8;
    fn free(p: *mut u8);
    fn exit(code: i32) -> !;
}

struct GeminiAlloc;
unsafe impl GlobalAlloc for GeminiAlloc {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 { malloc(layout.size()) }
    unsafe fn dealloc(&self, p: *mut u8, _layout: Layout) { free(p) }
}
#[global_allocator]
static ALLOC: GeminiAlloc = GeminiAlloc;

#[panic_handler]
fn panic(info: &PanicInfo) -> ! {
    eprint_str("RUST PANIC: ");
    if let Some(loc) = info.location() {
        eprint_str(loc.file());
        eprint_str(":");
        // print line via a tiny u32 formatter (no alloc in panic path)
        let mut buf = [0u8; 10];
        let mut n = loc.line();
        let mut i = 10;
        if n == 0 { buf[9] = b'0'; i = 9; }
        while n > 0 { i -= 1; buf[i] = b'0' + (n % 10) as u8; n /= 10; }
        unsafe {
            ffi::write(2, buf[i..].as_ptr(), (10 - i) as u32);
        }
    }
    unsafe { exit(101) }
}

// Prebuilt core/alloc objects carry unwind refs; panic=abort means these
// never execute. Stack probes are unneeded — user stacks are eagerly mapped.
#[no_mangle]
pub extern "C" fn rust_eh_personality() -> i32 { 0 }
#[no_mangle]
pub extern "C" fn _Unwind_Resume() -> ! { unsafe { exit(3) } }
// NOTE: no __rust_probestack/___chkstk_ms/_alloca shims here. Those are not
// optional stubs: on i686-pc-windows-gnu, frames over one page call them at
// function entry to PROBE AND ALLOCATE the frame (they must adjust esp).
// Empty or exiting versions silently break every large-frame function, so
// the real implementations must come from compiler_builtins.
