#ifndef MATH_H
#define MATH_H
#ifdef __cplusplus
extern "C" {
#endif
double fabs(double x);
double floor(double x);
double ceil(double x);
double round(double x);
long lrint(double x);
long long llrint(double x);
double fmod(double x, double y);
double sqrt(double x);
double pow(double x, double y);
double exp(double x);
double log(double x);
double sin(double x);
double cos(double x);
double tan(double x);
double atan2(double y, double x);
float  fabsf(float x);
float  roundf(float x);
float  floorf(float x);
float  ceilf(float x);
float  sqrtf(float x);
float  truncf(float x);
double rint(double x);
float  rintf(float x);
double copysign(double x, double y);
float  copysignf(float x, float y);
double log10(double x);
long   lround(double x);
int    isnan(double x);
int    isinf(double x);
int    isfinite(double x);
int    signbit(double x);
double atan(double x);
double asin(double x);
double acos(double x);
double trunc(double x);
double modf(double x, double* ip);
double frexp(double x, int* e);
double ldexp(double x, int e);
double fmin(double a, double b);
double fmax(double a, double b);
double log2(double x);
double exp2(double x);
double expm1(double x);
double log1p(double x);
double cbrt(double x);
double sinh(double x);
double cosh(double x);
double tanh(double x);
double asinh(double x);
double acosh(double x);
double atanh(double x);
double hypot(double x, double y);
double erf(double x);
double erfc(double x);
float  frexpf(float x, int* e);
float  ldexpf(float x, int e);
double nextafter(double x, double y);
#define HUGE_VAL (__builtin_huge_val())
#define HUGE_VALF (__builtin_huge_valf())
#define NAN      (__builtin_nanf(""))
#define INFINITY (__builtin_inff())
#ifdef __cplusplus
}
#endif
#endif
