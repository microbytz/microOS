// ctorlist.c — sentinel __CTOR_LIST__ for tcc-linked ELF binaries.
// libc.c's c_start iterates __CTOR_LIST__[1..] until NULL; PE ld
// synthesizes this symbol automatically, tcc's ELF linker does not.
// An empty list means no global C++ ctors run (fine for C programs).
// __asm__ label pins the ELF symbol name (PE gcc would prepend '_').
void (*__CTOR_LIST__[2])(void) __asm__("__CTOR_LIST__") = { 0, 0 };
