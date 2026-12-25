#ifndef GEMINI_NET_TIME_H
#define GEMINI_NET_TIME_H
#include <stdint.h>

// PIT ticks are approximately 18.2 Hz. Unsigned subtraction handles wrap.
#define NET_TICKS_PER_SECOND 18u
static inline int net_elapsed(uint32_t now, uint32_t start, uint32_t duration) {
    return (uint32_t)(now - start) >= duration;
}
#endif
