// Exception stress test: std::string/class throws through RAII frames,
// multi-catch, exception-in-handler, nested try, catch-by-base, terminate.
#include "stdio.h"
#include "string"
#include "exception"
#include "stdexcept"
#include "vector"

static int g_dtors;
struct Raii {
    std::string s;
    Raii(const char* n) : s(n) {}
    ~Raii() { g_dtors++; }
};

__attribute__((noinline))
static void deep3() {
    Raii r("level3");
    throw std::string("deep string error");
}
__attribute__((noinline))
static void deep2() {
    Raii r("level2");
    deep3();
}
__attribute__((noinline))
static void deep1() {
    Raii r("level1");
    deep2();
}

struct Base : public std::exception {
    int v;
    Base() : v(7) {}
    const char* what() const override { return "base-ex"; }
};
struct Derived : public Base { int more; };

// Multiple inheritance: B sits at a nonzero offset inside MI.
struct MIA { int a; virtual ~MIA() {} virtual const char* tag() const { return "A"; } };
struct MIB { int b; virtual ~MIB() {} virtual const char* tag() const { return "B"; } };
struct MI : MIA, MIB { int x; MI() : x(9) {} };
// Virtual inheritance: V's offset lives in the vtable, not the typeinfo.
struct VB { int v; virtual ~VB() {} VB() : v(55) {} };
struct VD : virtual VB { int d; };
// Non-polymorphic virtual base: no vptr, only a vbptr.
struct NVB { int v; NVB() : v(77) {} };
struct NVD : virtual NVB { int d; NVD() : d(8) {} };

__attribute__((noinline))
static void thrower_derived() {
    Derived d; d.more = 3;
    throw d;
}
__attribute__((noinline))
static void thrower_outofrange() {
    throw std::out_of_range("oor-through-base");
}
__attribute__((noinline))
static void thrower_mi() {
    throw MI();
}
__attribute__((noinline))
static void thrower_vb() {
    throw VD();
}

__attribute__((noinline))
static int run_tests() {
    // 1) std::string through 3 RAII frames -> catch const string&
    try { deep1(); }
    catch (const std::string& e) { printf("c1: %s\n", e.c_str()); }
    printf("dtors=%d (want 3)\n", g_dtors);

    // 2) catch-by-base: thrown Derived must match `const Base&` when it's
    //    the first compatible handler — exercises typeinfo __do_catch chains.
    try { thrower_derived(); }
    catch (const Base& b)    { printf("c2a: base caught v=%d\n", b.v); }
    catch (const Derived& d) { printf("wrong: caught Derived %d\n", d.more); }

    // 2b) two-level base match: std::exception& catches out_of_range
    try { thrower_outofrange(); }
    catch (const std::exception& e) { printf("c2b: %s\n", e.what()); }
    catch (const std::string& s)    { printf("wrong2: %s\n", s.c_str()); }

    // 3) throw inside a catch handler (nested exception)
    try {
        try { throw std::out_of_range("inner"); }
        catch (const std::out_of_range& e) {
            printf("c3a: %s\n", e.what());
            throw std::runtime_error("outer-from-handler");
        }
    } catch (const std::runtime_error& e) {
        printf("c3b: %s\n", e.what());
    }

    // 4) rethrow chain through two levels
    try {
        try { throw std::string("chain"); }
        catch (const std::string& e) {
            printf("c4a: %s\n", e.c_str());
            throw;
        }
    } catch (const std::string& e) { printf("c4b: rethrown %s\n", e.c_str()); }

    // 5) catch(...) on a string throw
    try { throw std::string("any"); }
    catch (...) { printf("c5: caught ...\n"); }

    // 6) container elements unwound
    try {
        std::vector<std::string> v;
        v.push_back("a"); v.push_back("b");
        throw std::string("vec-frame");
    } catch (const std::string& e) { printf("c6: %s\n", e.c_str()); }

    // 7) multiple inheritance: catch the NONZERO-offset base MIB
    //    (MIB is the second base — its subobject isn't at &MI).
    try { thrower_mi(); }
    catch (const MIB& b) { printf("c7: MIB caught tag=%s\n", b.tag()); }
    catch (const MIA& a) { printf("wrong7: caught MIA %s\n", a.tag()); }

    // 8) virtual base: VB lives at a vtable-computed offset inside VD
    try { thrower_vb(); }
    catch (const VB& v) { printf("c8: VB caught v=%d\n", v.v); }

    // 9) pointer catch: thrown MIB-typed value matches catch(MIB*)
    //    where MIB is the nonzero-offset base inside MI.
    try { throw new MI(); }
    catch (MIB* p)  { printf("c9: MIB* tag=%s\n", p->tag()); }
    catch (void* v) { printf("wrong9: void* %p\n", v); }

    // 9b) catch(void*) catches any pointer
    try { throw new MI(); }
    catch (NVB* a)  { printf("wrong9b: NVB* %p\n", a); }
    catch (void* v) { printf("c9b: void* %p\n", v); }

    // 10) non-polymorphic virtual base: no vptr on the thrown type —
    //     the vbptr still yields VB's offset.
    try { NVD o; o.d = 11; throw o; }
    catch (const NVB& v) { printf("c10: NVB caught v=%d\n", v.v); }

    printf("DONE\n");
    return 0;
}

extern "C" int main(void) { return run_tests(); }
