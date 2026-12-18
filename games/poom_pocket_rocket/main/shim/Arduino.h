/*
 * SPDX-License-Identifier: MIT
 *
 * Just enough of the Arduino and Arduboy2 API for Pocket Rocket on the POOM.
 * Drawing goes into Arduboy2Base::sBuffer (the Arduboy page layout); pr_hw.c
 * sends it to the POOM screen, reads the POOM buttons and keeps the frame rate.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "avr/pgmspace.h"
#include "Arduboy2.h" /* the POOM display module: BLACK, WHITE, poom_arduboy_*() */
#include "pr_hw.h"

/* Arduboy button bits. */
#define UP_BUTTON    (128U)
#define RIGHT_BUTTON (64U)
#define LEFT_BUTTON  (32U)
#define DOWN_BUTTON  (16U)
#define A_BUTTON     (8U)
#define B_BUTTON     (4U)

#define ARDUBOY_NO_USB

#ifdef __cplusplus
class Arduboy2Base
{
public:
    static inline uint8_t sBuffer[PR_SCREEN_BYTES];

    void begin() {}
    void boot() {}
    void display() { pr_display(sBuffer); }
    void display(bool clear)
    {
        pr_display(sBuffer);
        if (clear)
        {
            memset(sBuffer, 0, sizeof(sBuffer));
        }
    }
    void clear() { memset(sBuffer, 0, sizeof(sBuffer)); }

    void setFrameRate(uint8_t rate) { pr_set_frame_rate(rate); }
    bool nextFrame() { return pr_next_frame(); }

    void pollButtons()
    {
        prev_ = cur_;
        cur_ = pr_buttons();
    }
    uint8_t buttonsState() { return pr_buttons(); }
    bool pressed(uint8_t buttons) { return (pr_buttons() & buttons) == buttons; }
    bool anyPressed(uint8_t buttons) { return (pr_buttons() & buttons) != 0U; }
    bool notPressed(uint8_t buttons) { return (pr_buttons() & buttons) == 0U; }
    bool justPressed(uint8_t button) { return ((prev_ & button) == 0U) && ((cur_ & button) != 0U); }
    bool justReleased(uint8_t button) { return ((prev_ & button) != 0U) && ((cur_ & button) == 0U); }

private:
    uint8_t cur_ = 0U;
    uint8_t prev_ = 0U;
};
#endif
