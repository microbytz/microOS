#ifndef FRAME_PACER_H
#define FRAME_PACER_H
#include <stdint.h>

// PIT channel 0 runs near 100 Hz. Present at most every two ticks.
#define FRAME_CLOCK_HZ 100u
#define PIT_INPUT_HZ 1193180u
#define PIT_FRAME_DIVISOR ((PIT_INPUT_HZ + FRAME_CLOCK_HZ / 2u) / FRAME_CLOCK_HZ)
#define FRAME_INTERVAL_TICKS 2u
#define LEGACY_PIT_PERIOD 65536u

typedef struct {
    uint32_t last_present_tick;
    uint8_t presented;
} frame_pacer_t;

// Unsigned subtraction also handles a clock wrap.
static inline int frame_pacer_ready(const frame_pacer_t *p, uint32_t now) {
    return !p->presented || (uint32_t)(now - p->last_present_tick) >= FRAME_INTERVAL_TICKS;
}
static inline void frame_pacer_presented(frame_pacer_t *p, uint32_t now) {
    p->last_present_tick = now;
    p->presented = 1;
}
// Preserve the original BIOS-rate timer used by sleeps, networking and apps.
static inline int frame_clock_legacy_tick(uint32_t *phase) {
    *phase += PIT_FRAME_DIVISOR;
    if (*phase < LEGACY_PIT_PERIOD) return 0;
    *phase -= LEGACY_PIT_PERIOD;
    return 1;
}
#endif
