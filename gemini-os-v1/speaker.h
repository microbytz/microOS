#ifndef SPEAKER_H
#define SPEAKER_H

#include <stdint.h>

// PC Speaker functions
void speaker_init();
void speaker_beep(uint32_t frequency);
void speaker_stop();
void speaker_play_tone(uint32_t frequency, uint32_t duration_ms);

#endif
