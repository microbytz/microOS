#ifndef _FENV_H
#define _FENV_H

// x87 rounding modes
#define FE_TONEAREST    0
#define FE_DOWNWARD     0x400
#define FE_UPWARD       0x800
#define FE_TOWARDZERO   0xC00

// x87 exception flags
#define FE_INVALID      0x01
#define FE_DENORMAL     0x02
#define FE_DIVBYZERO    0x04
#define FE_OVERFLOW     0x08
#define FE_UNDERFLOW    0x10
#define FE_INEXACT      0x20
#define FE_ALL_EXCEPT   0x3F

typedef unsigned short fenv_t;
typedef unsigned short fexcept_t;

static inline int fegetround(void) { return FE_TONEAREST; }
static inline int fesetround(int r) { (void)r; return 0; }
static inline int fegetenv(fenv_t* e) { (void)e; return 0; }
static inline int fesetenv(const fenv_t* e) { (void)e; return 0; }
static inline int feclearexcept(int e) { (void)e; return 0; }
static inline int fetestexcept(int e) { (void)e; return 0; }
static inline int feraiseexcept(int e) { (void)e; return 0; }

#endif
