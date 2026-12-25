// Minimal C++ runtime for Gemini OS apps: operator new/delete over malloc,
// plus the __cxa_* ABI stubs GCC references. No exceptions, no RTTI — apps
// must compile with -fno-exceptions -fno-rtti.
typedef unsigned int size_t;
extern "C" void* malloc(unsigned);
extern "C" void free(void*);
extern "C" int puts(const char*);
extern "C" void exit(int) __attribute__((noreturn));

void* operator new(size_t n)   { return malloc(n); }
void* operator new[](size_t n) { return malloc(n); }
void operator delete(void* p) noexcept              { free(p); }
void operator delete(void* p, size_t) noexcept      { free(p); }
void operator delete[](void* p) noexcept            { free(p); }
void operator delete[](void* p, size_t) noexcept    { free(p); }

extern "C" void __cxa_pure_virtual() {
    puts("fatal: pure virtual function call");
    exit(1);
}
extern "C" int  __cxa_atexit(void*, void*, void*)  { return 0; }
extern "C" int  __cxa_guard_acquire(void*)          { return 1; }
extern "C" void __cxa_guard_release(void*)          {}
extern "C" void __cxa_guard_abort(void*)            {}
extern "C" { void* __dso_handle = 0; }
extern "C" void abort(void);               // provided by libc.c
extern "C" void __cxa_throw_bad_array_new_length() { abort(); }
extern "C" int printf(const char*, ...);

// C++-linkage assert handler (glibc <cassert> convention — NOT extern "C")
void __assert_fail(const char* expr, const char* file, int line) {
    printf("assert failed: %s (%s:%d)\n", expr, file, line);
    abort();
}

// ---- iostream globals ----
#include <iostream>
namespace std {
fd_streambuf cout_sb(1);
fd_streambuf cerr_sb(2);
fd_ostream   cout(1, &cout_sb);
fd_ostream   cerr(2, &cerr_sb);
istream      cin;
} // namespace std

// Itanium ABI: return the thrown object pointer from the exception header.
extern "C" void* __cxa_get_exception_ptr(void* hdr) {
    return (char*)hdr + sizeof(void*) * 6;   // skip cxa_exception header fields
}
// minimal __dynamic_cast — we don't do real RTTI graph walking; for the
// patterns taskwarrior uses (downcast to known types) we just return src.
extern "C" void* __dynamic_cast(const void* src, const void*, const void*,
                                ptrdiff_t) {
    return const_cast<void*>(src);
}
