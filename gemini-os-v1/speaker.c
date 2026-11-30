#include "speaker.h"
#include "util.h"
#include <stdint.h>

// PC Speaker ports
#define SPEAKER_PORT 0x61
#define PIT_COMMAND_PORT 0x43
#define PIT_CHANNEL2_PORT 0x42

// PIT frequency is 1193180 Hz
#define PIT_FREQUENCY 1193180

void speaker_init() {
    // Initialize PIT channel 2 for speaker
    // Channel 2, square wave, 16-bit divisor
    outb(PIT_COMMAND_PORT, 0xB6);
}

void speaker_beep(uint32_t frequency) {
    if (frequency == 0) {
        speaker_stop();
        return;
    }
    
    // Calculate divisor for the frequency — clamp to the PIT's 16-bit range
    // (frequencies below ~18Hz would otherwise wrap the divisor).
    uint32_t divisor = PIT_FREQUENCY / frequency;
    if (divisor > 0xFFFF) divisor = 0xFFFF;
    if (divisor == 0) divisor = 1;
    
    // Set divisor (low byte then high byte)
    outb(PIT_CHANNEL2_PORT, divisor & 0xFF);
    outb(PIT_CHANNEL2_PORT, (divisor >> 8) & 0xFF);
    
    // Turn on speaker (bit 0 and bit 2 of port 0x61)
    uint8_t speaker_status = inb(SPEAKER_PORT);
    outb(SPEAKER_PORT, speaker_status | 0x03);
}

void speaker_stop() {
    // Turn off speaker (clear bit 0 and bit 2 of port 0x61)
    uint8_t speaker_status = inb(SPEAKER_PORT);
    outb(SPEAKER_PORT, speaker_status & ~0x03);
}

void speaker_play_tone(uint32_t frequency, uint32_t duration_ms) {
    speaker_beep(frequency);
    
    // Simple delay loop (not accurate but works for basic beeps)
    // For more accurate timing, we'd use the timer. Cap the duration so
    // duration_ms * 10000 can't wrap u32 (~429s).
    if (duration_ms > 420000) duration_ms = 420000;
    uint32_t delay = duration_ms * 10000;
    volatile uint32_t i;
    for (i = 0; i < delay; i++) {
        __asm__ volatile ("nop");
    }
    
    speaker_stop();
}
