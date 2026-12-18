/*
 * SPDX-License-Identifier: MIT
 *
 * Starts the POOM side, then runs the game's Arduino-style setup() and
 * loop() for ever, as the Arduino core does on the Arduboy.
 */
#include "jh_hw.h"

void setup();
void loop();

extern "C" void app_main(void)
{
    jh_init();
    setup();
    for (;;)
    {
        loop();
    }
}
