// sjtest — smoke test for setjmp/longjmp, the new libm functions,
// and interactive console stdin (type a line, it echoes and reads back).
#include <stdio.h>
#include <setjmp.h>
#include <math.h>

int main(int argc, char** argv) {
    jmp_buf env;
    int r = setjmp(env);
    if (r == 0) {
        printf("setjmp saved, calling longjmp(env, 7)...\n");
        longjmp(env, 7);
        printf("BUG: unreachable after longjmp\n");
    } else {
        printf("longjmp landed, r=%d (want 7)\n", r);
    }

    int e;
    double m = frexp(12.0, &e);
    printf("frexp(12)=%g e=%d (want 0.75,4)\n", m, e);
    printf("ldexp(3,4)=%g (want 48)\n", ldexp(3.0, 4));
    printf("asin(0.5)=%f acos(0.5)=%f atan(1)=%f\n",
           asin(0.5), acos(0.5), atan(1.0));
    double ip;
    double frac3 = modf(3.75, &ip);   // separate eval — arg order unspecified
    printf("modf(3.75) frac=%f int=%f\n", frac3, ip);
    printf("log2(8)=%f cbrt(27)=%f sinh(1)=%f\n", log2(8.0), cbrt(27.0), sinh(1.0));
    printf("trunc(-2.7)=%f signbit(-1)=%d isfinite(1)=%d\n",
           trunc(-2.7), signbit(-1.0), isfinite(1.0));

    if (argc < 2) {
        // Interactive mode: blocks on stdin — only run this when a human
        // is at the console (skipping keeps the boot autotest from
        // claiming stdin ownership forever).
        printf("type a line> ");
        fflush((FILE*)0);
        char line[96];
        if (fgets(line, sizeof(line), stdin)) {
            printf("you typed: %s", line);
        } else {
            printf("fgets failed\n");
        }
    }
    printf("SJTEST done\n");
    return 0;
}
