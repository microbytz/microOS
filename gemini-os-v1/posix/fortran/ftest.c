// ftest.c -- C driver for the Fortran kernels in ftest.f90.
// Fortran dummies arrive by reference; gfortran's i386pe symbol for
// `subroutine ft_fib` is `_ft_fib_`, matched by declaring ft_fib_ here.
#include "stdio.h"
#include "string.h"

extern void ft_fib_(int* n, int* r);
extern void ft_gcd_(int* a, int* b, int* g);
extern void ft_primes_(int* n, int* cnt);
extern void ft_dot_(int* n, int* a, int* b, int* d);
extern void ft_ddot_(int* n, double* a, double* b, double* d);
extern void ft_sort_(int* n, int* a);

int main(void) {
    int n, r, g, cnt, d, i;
    int arr1[8] = { 5, 2, 9, 1, 7, 3, 8, 4 };
    int arr2[8] = { 1, 6, 2, 8, 3, 5, 4, 7 };
    int srt[8];
    double da[4] = { 1.5, 2.5, 3.5, 4.5 };
    double db[4] = { 2.0, 3.0, 4.0, 5.0 };
    double dd;
    char buf[128];
    FILE* f;

    n = 20; ft_fib_(&n, &r);
    printf("FORTRAN:fib(20)=%d\n", r);

    { int a = 1071, b = 462;
      ft_gcd_(&a, &b, &g);
      printf("FORTRAN:gcd=%d\n", g); }

    n = 1000; ft_primes_(&n, &cnt);
    printf("FORTRAN:primes<=1000=%d\n", cnt);

    n = 8; ft_dot_(&n, arr1, arr2, &d);
    printf("FORTRAN:dot=%d\n", d);

    n = 4; ft_ddot_(&n, da, db, &dd);
    printf("FORTRAN:ddot=%f\n", dd);   /* gemlibc printf: no precision spec */

    memcpy(srt, arr1, sizeof(srt));
    n = 8; ft_sort_(&n, srt);
    printf("FORTRAN:sorted=%d_%d_%d_%d_%d_%d_%d_%d\n",
           srt[0], srt[1], srt[2], srt[3], srt[4], srt[5], srt[6], srt[7]);

    f = fopen("/APPS/FTEST.TXT", "r");
    if (f) {
        if (fgets(buf, sizeof(buf), f))
            printf("FORTRAN:file=%s", buf);
        fclose(f);
    } else {
        printf("FORTRAN:file:missing\n");
    }
    printf("FORTRAN:DONE\n");
    return 0;
}
