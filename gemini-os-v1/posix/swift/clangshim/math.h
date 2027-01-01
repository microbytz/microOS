/* Minimal math.h shim for the freestanding Embedded Swift clang target.
 * Only what sdk/truetype.c and stb_truetype need; implementations live in
 * posix/swift/runtime.c. Precision is renderer-grade, not libm-grade. */
#ifndef GEMINI_SWIFT_CLANGSHIM_MATH_H
#define GEMINI_SWIFT_CLANGSHIM_MATH_H
double floor(double x);
double ceil(double x);
float floorf(float x);
float ceilf(float x);
double fabs(double x);
float fabsf(float x);
double sqrt(double x);
double fmod(double x, double y);
double pow(double x, double y);
double cos(double x);
double acos(double x);
#endif
