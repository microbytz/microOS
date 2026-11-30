// seq — print number sequence [first [inc]] last
#include "stdio.h"
#include "stdlib.h"
int main(int argc, char** argv, char** envp) {
    (void)envp;
    long first = 1, inc = 1, last;
    if (argc == 2) last = atol(argv[1]);
    else if (argc == 3) { first = atol(argv[1]); last = atol(argv[2]); }
    else if (argc == 4) { first = atol(argv[1]); inc = atol(argv[2]); last = atol(argv[3]); }
    else { fputs("usage: seq [first [inc]] last\n", stderr); return 1; }
    if (!inc) { fputs("seq: zero increment\n", stderr); return 1; }
    if (inc > 0) for (long v = first; v <= last; v += inc) printf("%ld\n", v);
    else         for (long v = first; v >= last; v += inc) printf("%ld\n", v);
    return 0;
}
