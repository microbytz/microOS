#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../frame_pacer.h"
int main(void) {
    frame_pacer_t p = {0};
    assert(frame_pacer_ready(&p, 0));
    frame_pacer_presented(&p, UINT32_MAX - 1);
    assert(!frame_pacer_ready(&p, UINT32_MAX));
    assert(frame_pacer_ready(&p, 0));
    frame_pacer_presented(&p, 100);
    assert(!frame_pacer_ready(&p, 101));
    assert(frame_pacer_ready(&p, 102));
    uint32_t phase = 0, legacy = 0;
    for (uint32_t i = 0; i < 1000000; i++) legacy += frame_clock_legacy_tick(&phase);
    uint64_t cycles = (uint64_t)1000000 * PIT_FRAME_DIVISOR;
    assert(legacy == cycles / LEGACY_PIT_PERIOD);
    assert(phase == cycles % LEGACY_PIT_PERIOD);
    puts("Frame pacing tests passed");
    return 0;
}
