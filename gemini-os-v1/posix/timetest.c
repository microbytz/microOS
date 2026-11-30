// P5 time/process test: gettimeofday, time, times, sleep, kill, ENOSYS stubs.
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "glibc_min.h"

int main(void) {
    struct timeval tv;
    gettimeofday(&tv, 0);
    printf("gettimeofday: sec=%u usec=%u\n", tv.tv_sec, tv.tv_usec);
    printf("time(NULL) = %u\n", time(0));

    struct tms tm;
    unsigned t0 = times(&tm);
    usleep(200000);          // ~0.2s
    unsigned t1 = times(&tm);
    printf("times: %u -> %u (delta=%u ticks)\n", t0, t1, t1 - t0);

    printf("fork() = %d (want -38 ENOSYS)\n", fork());
    printf("wait() = %d\n", wait(0));
    printf("kill(9999) = %d (want -3 ESRCH)\n", kill(9999, 15));
    printf("DONE\n");
    return 0;
}
