// Exception test: throw/catch, type match, RAII cleanup, rethrow, catch(...).
#include "stdio.h"

struct Err { int code; };
struct Other { int x; };

static int dtors;
struct RaiiGuard {
    RaiiGuard()  {}
    ~RaiiGuard() { dtors++; }   // must run during stack unwinding
};

static int level2(bool doThrow) {
    RaiiGuard g;                // cleanup pad — dtor must fire on unwind
    if (doThrow) { Err e; e.code = 42; throw e; }
    return 1;
}
static int level1() {
    try {
        return level2(true);
    } catch (const Other&) {    // wrong type — should NOT match
        return -1;
    }
    // no return — unwinds through
}

static void rethrower() {
    try {
        Err e; e.code = 5;
        throw e;
    } catch (Err& e) {
        printf("rethrow: caught %d, rethrowing\n", e.code);
        throw;                  // rethrow
    }
}

// keep main thin: its aligned-stack prologue uses def_cfa ecx which
// the minimal unwinder doesn't track; run all exception tests here.
__attribute__((noinline))
static int run_tests() {
    // 1) type-matched catch through a frame with a cleanup
    try {
        level1();
    } catch (Err& e) {
        printf("caught Err code=%d\n", e.code);
    }
    printf("raii dtors ran=%d\n", dtors);

    // 2) throw int (fundamental type info)
    try { throw 7; }
    catch (int v) { printf("caught int %d\n", v); }

    // 3) catch-all
    try { Other o; o.x = 9; throw o; }
    catch (...) { printf("caught ...\n"); }

    // 4) rethrow
    try { rethrower(); }
    catch (Err& e) { printf("rethrown code=%d\n", e.code); }

    // 5) no-throw path still fine
    printf("no-throw level2=%d\n", level2(false));

    printf("DONE\n");
    return 0;
}

extern "C" int main(void) {
    return run_tests();
}
