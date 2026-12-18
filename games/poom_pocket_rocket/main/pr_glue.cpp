/*
 * SPDX-License-Identifier: MIT
 *
 * Calls Pocket Rocket's Arduino-style setup() and loop() from the C side.
 */
#include "pr_hw.h"

void setup();
void loop();

extern "C" void pr_game_setup(void)
{
    setup();
}

extern "C" void pr_game_loop(void)
{
    loop();
}
