/*
 * SPDX-License-Identifier: MIT
 *
 * ArduboyTones and ArduboyPlaytune for the POOM's buzzer.
 *
 * On the Arduboy both libraries toggle the speaker pins from timer
 * interrupts. Here one 1 ms tick (jay_sound_tick_1ms, called by jh_hw.c)
 * steps the sequences and is the only code that sets the buzzer, so a game
 * call never races the buzzer. Timing follows the libraries: durations and
 * score waits in milliseconds, duration 0 plays until stopped, nothing is
 * heard while the game's sound switch is off.
 *
 * The note table is from ArduboyPlaytune (MIT, see THIRD_PARTY.md).
 */

#include "ArduboyPlaytune.h"
#include "ArduboyTones.h"

#include <stddef.h>
#include <stdint.h>

#include "jh_hw.h"

/* ------------------------------------------------------------------ */
/* ArduboyTones                                                          */
/* ------------------------------------------------------------------ */

static bool (*s_tones_en)() = NULL;
static uint16_t s_tones_buf[7];
static const uint16_t *s_tones_seq = NULL;
static uint16_t s_tones_idx = 0;
static bool s_tones_playing = false;
static int32_t s_tones_left = 0; /* ms left of this tone, -1 = until stopped */
static uint16_t s_tones_hz = 0;

static bool tones_enabled_(void)
{
    return (s_tones_en == NULL) ? true : s_tones_en();
}

/* Move to the next tone of the sequence (lock held). */
static void tones_next_(void)
{
    bool repeated = false;
    for (int guard = 0; guard < 4; guard++)
    {
        uint16_t freq = s_tones_seq[s_tones_idx++];
        if (freq == TONES_END)
        {
            s_tones_playing = false;
            s_tones_hz = 0;
            s_tones_left = 0;
            return;
        }
        if (freq == TONES_REPEAT)
        {
            if (repeated)
            {
                break; /* a sequence with no tones in it */
            }
            repeated = true;
            s_tones_idx = 0;
            continue;
        }
        const uint16_t dur = s_tones_seq[s_tones_idx++];
        freq &= (uint16_t)~TONE_HIGH_VOLUME;
        s_tones_playing = true;
        s_tones_hz = (freq == 0U || !tones_enabled_()) ? 0U : freq;
        s_tones_left = (dur == 0U) ? -1 : (int32_t)dur;
        return;
    }
    s_tones_playing = false;
    s_tones_hz = 0;
    s_tones_left = 0;
}

static void tones_start_(const uint16_t *seq)
{
    jh_lock();
    s_tones_seq = seq;
    s_tones_idx = 0;
    tones_next_();
    jh_unlock();
}

ArduboyTones::ArduboyTones(bool (*outEn)())
{
    s_tones_en = outEn;
}

void ArduboyTones::tone(uint16_t freq, uint16_t dur)
{
    jh_lock();
    s_tones_buf[0] = freq;
    s_tones_buf[1] = dur;
    s_tones_buf[2] = TONES_END;
    s_tones_seq = s_tones_buf;
    s_tones_idx = 0;
    tones_next_();
    jh_unlock();
}

void ArduboyTones::tone(uint16_t freq1, uint16_t dur1, uint16_t freq2, uint16_t dur2)
{
    jh_lock();
    s_tones_buf[0] = freq1;
    s_tones_buf[1] = dur1;
    s_tones_buf[2] = freq2;
    s_tones_buf[3] = dur2;
    s_tones_buf[4] = TONES_END;
    s_tones_seq = s_tones_buf;
    s_tones_idx = 0;
    tones_next_();
    jh_unlock();
}

void ArduboyTones::tone(uint16_t freq1, uint16_t dur1, uint16_t freq2, uint16_t dur2, uint16_t freq3,
                        uint16_t dur3)
{
    jh_lock();
    s_tones_buf[0] = freq1;
    s_tones_buf[1] = dur1;
    s_tones_buf[2] = freq2;
    s_tones_buf[3] = dur2;
    s_tones_buf[4] = freq3;
    s_tones_buf[5] = dur3;
    s_tones_buf[6] = TONES_END;
    s_tones_seq = s_tones_buf;
    s_tones_idx = 0;
    tones_next_();
    jh_unlock();
}

void ArduboyTones::tones(const uint16_t *tones)
{
    if (tones != NULL)
    {
        tones_start_(tones);
    }
}

void ArduboyTones::tonesInRAM(uint16_t *tones)
{
    if (tones != NULL)
    {
        tones_start_(tones);
    }
}

void ArduboyTones::noTone()
{
    jh_lock();
    s_tones_playing = false;
    s_tones_hz = 0;
    s_tones_left = 0;
    jh_unlock();
}

bool ArduboyTones::playing()
{
    return s_tones_playing;
}

/* ------------------------------------------------------------------ */
/* ArduboyPlaytune                                                       */
/* ------------------------------------------------------------------ */

/* MIDI note frequencies times 2 (from ArduboyPlaytune). */
static const uint8_t k_note_f2_byte[48] = {
    16,  17,  18,  19,  21,  22,  23,  24,  26,  28,  29,  31,  33,  35,  37,  39,
    41,  44,  46,  49,  52,  55,  58,  62,  65,  69,  73,  78,  82,  87,  92,  98,
    104, 110, 117, 123, 131, 139, 147, 156, 165, 175, 185, 196, 208, 220, 233, 247};
static const uint16_t k_note_f2_word[80] = {
    262,   277,   294,   311,   330,   349,   370,   392,   415,   440,   466,   494,   523,   554,
    587,   622,   659,   698,   740,   784,   831,   880,   932,   988,   1047,  1109,  1175,  1245,
    1319,  1397,  1480,  1568,  1661,  1760,  1865,  1976,  2093,  2217,  2349,  2489,  2637,  2794,
    2960,  3136,  3322,  3520,  3729,  3951,  4186,  4435,  4699,  4978,  5274,  5588,  5920,  6272,
    6645,  7040,  7459,  7902,  8372,  8870,  9397,  9956,  10548, 11175, 11840, 12544, 13290, 14080,
    14917, 15804, 16744, 17740, 18795, 19912, 21096, 22351, 23680, 25088};

#define PT_OP_PLAYNOTE 0x90
#define PT_OP_STOPNOTE 0x80
#define PT_OP_RESTART 0xE0
#define PT_OP_STOP 0xF0

static bool (*s_pt_en)() = NULL;
static uint8_t s_pt_chans = 0;
static const uint8_t *s_pt_start = NULL;
static const uint8_t *s_pt_cursor = NULL;
static volatile bool s_pt_playing = false;
static uint32_t s_pt_wait = 0;      /* ms left of the current score wait */
static uint16_t s_pt_note_hz[2];    /* note sounding on each channel, 0 = none */
static bool s_pt_muted = false;     /* sound was off when the note started */
static bool s_pt_tone_playing = false;
static int32_t s_pt_tone_left = 0;  /* -1 = until stopped */
static uint16_t s_pt_tone_hz = 0;

static bool pt_enabled_(void)
{
    return (s_pt_en == NULL) ? true : s_pt_en();
}

static void pt_play_note_(uint8_t chan, uint8_t note)
{
    if (chan >= s_pt_chans || chan >= 2U || note > 127U)
    {
        return;
    }
    const uint16_t f2 = (note < 48U) ? k_note_f2_byte[note] : k_note_f2_word[note - 48U];
    s_pt_note_hz[chan] = (uint16_t)((f2 + 1U) / 2U);
}

static void pt_stop_note_(uint8_t chan)
{
    if (chan < 2U)
    {
        s_pt_note_hz[chan] = 0;
    }
}

/* Do score commands until a wait or the end (lock held). */
static void pt_step_(void)
{
    for (int guard = 0; guard < 2048; guard++)
    {
        const uint8_t command = *s_pt_cursor++;
        const uint8_t opcode = command & 0xF0U;
        const uint8_t chan = command & 0x0FU;
        if (opcode == PT_OP_STOPNOTE)
        {
            pt_stop_note_(chan);
        }
        else if (opcode == PT_OP_PLAYNOTE)
        {
            s_pt_muted = !pt_enabled_();
            pt_play_note_(chan, *s_pt_cursor++);
        }
        else if (opcode < 0x80U)
        {
            const uint32_t duration = ((uint32_t)command << 8) | *s_pt_cursor++;
            s_pt_wait = (duration == 0U) ? 1U : duration;
            return;
        }
        else if (opcode == PT_OP_RESTART)
        {
            s_pt_cursor = s_pt_start;
        }
        else if (opcode == PT_OP_STOP)
        {
            s_pt_playing = false;
            return;
        }
    }
    /* A score that never waits: stop it rather than hang. */
    s_pt_playing = false;
    s_pt_note_hz[0] = 0;
    s_pt_note_hz[1] = 0;
}

ArduboyPlaytune::ArduboyPlaytune(bool (*outEn)())
{
    s_pt_en = outEn;
}

void ArduboyPlaytune::initChannel(uint8_t pin)
{
    (void)pin;
    jh_lock();
    if (s_pt_chans < 2U)
    {
        s_pt_chans++;
    }
    jh_unlock();
}

void ArduboyPlaytune::playNote(uint8_t chan, uint8_t note)
{
    jh_lock();
    s_pt_muted = !pt_enabled_();
    pt_play_note_(chan, note);
    jh_unlock();
}

void ArduboyPlaytune::stopNote(uint8_t chan)
{
    jh_lock();
    pt_stop_note_(chan);
    jh_unlock();
}

void ArduboyPlaytune::playScore(const uint8_t *score)
{
    if (score == NULL)
    {
        return;
    }
    jh_lock();
    s_pt_start = score;
    s_pt_cursor = score;
    s_pt_playing = true;
    pt_step_();
    jh_unlock();
}

void ArduboyPlaytune::stopScore()
{
    jh_lock();
    s_pt_note_hz[0] = 0;
    s_pt_note_hz[1] = 0;
    s_pt_playing = false;
    jh_unlock();
}

void ArduboyPlaytune::closeChannels()
{
    jh_lock();
    s_pt_note_hz[0] = 0;
    s_pt_note_hz[1] = 0;
    s_pt_playing = false;
    s_pt_tone_playing = false;
    s_pt_tone_hz = 0;
    s_pt_chans = 0;
    jh_unlock();
}

bool ArduboyPlaytune::playing()
{
    return s_pt_playing;
}

void ArduboyPlaytune::tone(unsigned int frequency, unsigned long duration)
{
    /* Like the library: no tone while sound is off or with one channel. */
    if (!pt_enabled_() || s_pt_chans < 2U || frequency == 0U)
    {
        return;
    }
    jh_lock();
    s_pt_tone_playing = true;
    s_pt_tone_hz = (frequency > 0xFFFFU) ? 0xFFFFU : (uint16_t)frequency;
    s_pt_tone_left = (duration == 0UL) ? -1 : (int32_t)((duration > 0x7FFFFFFFUL) ? 0x7FFFFFFFUL : duration);
    jh_unlock();
}

void ArduboyPlaytune::toneMutesScore(bool mute)
{
    (void)mute; /* one buzzer: a tone always covers the music */
}

/* ------------------------------------------------------------------ */
/* The 1 ms tick                                                         */
/* ------------------------------------------------------------------ */

extern "C" void jay_sound_tick_1ms(void)
{
    static uint16_t s_last_hz = 0xFFFFU;
    uint16_t hz = 0;

    jh_lock();

    if (s_tones_playing && s_tones_left > 0)
    {
        if (--s_tones_left == 0)
        {
            tones_next_();
        }
    }

    if (s_pt_tone_playing && s_pt_tone_left > 0)
    {
        if (--s_pt_tone_left == 0)
        {
            s_pt_tone_playing = false;
            s_pt_tone_hz = 0;
        }
    }

    if (s_pt_playing && s_pt_wait > 0U)
    {
        if (--s_pt_wait == 0U)
        {
            pt_step_();
        }
    }

    if (s_pt_tone_playing)
    {
        hz = s_pt_tone_hz;
    }
    else if (s_tones_playing)
    {
        hz = s_tones_hz;
    }
    else if (!s_pt_muted)
    {
        hz = (s_pt_note_hz[1] != 0U) ? s_pt_note_hz[1] : s_pt_note_hz[0];
    }

    jh_unlock();

    if (hz != s_last_hz)
    {
        s_last_hz = hz;
        jh_buzzer(hz);
    }
}
