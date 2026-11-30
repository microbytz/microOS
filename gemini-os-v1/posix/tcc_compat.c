// tcc_compat.c — stubs for tcc features Gemini OS doesn't provide.
// No dynamic loading (-l*.so), no -run (tccrun.c is not linked).
#include "tcc.h"

void* dlopen(const char* filename, int flag) {
    (void)filename; (void)flag; return 0;
}
void dlclose(void* p) { (void)p; }
void* dlsym(void* handle, const char* symbol) {
    (void)handle; (void)symbol; return 0;
}

// i386 long double is 64-bit anyway — plain strtod semantics.
long double strtold(const char* s, char** e) {
    return (long double)strtod(s, e);
}

// No in-memory run: compiling to ELF/object is the supported path.
int tcc_run(TCCState* s, int argc, char** argv) {
    (void)s; (void)argc; (void)argv;
    return -1;
}
void tcc_run_free(TCCState* s) { (void)s; }
void tcc_set_num_callers(int n) { (void)n; }
