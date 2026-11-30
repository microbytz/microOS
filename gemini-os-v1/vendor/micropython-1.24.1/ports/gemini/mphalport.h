#include "unistd.h"
#include "time.h"

static inline mp_uint_t mp_hal_stdout_tx_strn(const char *str, size_t len) {
    write(1, (void*)str, (unsigned)len);
    return len;
}

static inline int mp_hal_stdin_rx_chr(void) {
    char c;
    int n = read(0, &c, 1);
    return n > 0 ? (unsigned char)c : 0x04;   // EOF -> Ctrl-D
}

static inline mp_uint_t mp_hal_ticks_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, 0);
    return (mp_uint_t)(tv.tv_sec * 1000 + tv.tv_usec / 1000);
}

static inline void mp_hal_delay_ms(mp_uint_t ms) {
    // Poll the wall clock; yield one tick per iteration so other procs run.
    mp_uint_t start = mp_hal_ticks_ms();
    while (mp_hal_ticks_ms() - start < ms) {
        __asm__ volatile("mov $1, %%ebx; mov $11, %%eax; int $0x80"
                         ::: "eax", "ebx", "memory");
    }
}

static inline void mp_hal_set_interrupt_char(char c) { (void)c; }
