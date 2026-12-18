/*
 * SPDX-License-Identifier: MIT
 *
 * The ArduboyTones API (Scott Allen, MIT, see THIRD_PARTY.md) for the POOM's
 * buzzer. Same rules as the library: a sequence is frequency, duration (ms)
 * pairs ending in TONES_END or TONES_REPEAT, frequency 0 is a rest, duration
 * 0 plays until stopped, and nothing is heard while sound is off. The POOM
 * has one volume, so TONE_HIGH_VOLUME is ignored.
 */
#pragma once

#include <stdint.h>

#include "ArduboyTonesPitches.h"

#define TONES_END 0x8000
#define TONES_REPEAT 0x8001
#define TONE_HIGH_VOLUME 0x8000
#define VOLUME_IN_TONE 0
#define VOLUME_ALWAYS_NORMAL 1
#define VOLUME_ALWAYS_HIGH 2

class ArduboyTones
{
public:
    ArduboyTones(bool (*outEn)());

    static void tone(uint16_t freq, uint16_t dur = 0);
    static void tone(uint16_t freq1, uint16_t dur1, uint16_t freq2, uint16_t dur2);
    static void tone(uint16_t freq1, uint16_t dur1, uint16_t freq2, uint16_t dur2, uint16_t freq3, uint16_t dur3);
    static void tones(const uint16_t *tones);
    static void tonesInRAM(uint16_t *tones);
    static void noTone();
    static void volumeMode(uint8_t mode) { (void)mode; }
    static bool playing();
};
