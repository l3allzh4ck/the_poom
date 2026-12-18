/*
 * SPDX-License-Identifier: MIT
 *
 * The ArduboyPlaytune API (MIT, see THIRD_PARTY.md) for the POOM's single
 * buzzer. Scores use the Playtune format (0x9t note on, 0x8t note off, 0xF0
 * stop, 0xE0 restart, otherwise a 15-bit big-endian wait in ms). With one
 * buzzer, a tone() plays over the music while it lasts, and of two music
 * channels the higher one is heard.
 */
#pragma once

#include <stdint.h>

class ArduboyPlaytune
{
public:
    ArduboyPlaytune(bool (*outEn)());

    static void initChannel(uint8_t pin);
    void playScore(const uint8_t *score);
    void stopScore();
    void closeChannels();
    bool playing();
    void tone(unsigned int frequency, unsigned long duration);
    void toneMutesScore(bool mute);
    static void playNote(uint8_t chan, uint8_t note);
    static void stopNote(uint8_t chan);
};
