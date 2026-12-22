// SPDX-License-Identifier: MIT
// Sound (the buzzer) and lights (the RGB LEDs) for CyberLab, on the device.
#pragma once
#include "cl_ui.h"

void cl_fx_start(const ClSettings* s);    // claim the buzzer and LEDs
void cl_fx_settings(const ClSettings* s); // sound/lights switched or levels moved
void cl_fx_play(uint16_t sfx);            // SFX_* bits from cl_game_take_sfx()
void cl_fx_cursor(bool lit);              // one LED follows the opening's cursor
void cl_fx_stop(void);                    // silence, lights off, release

// Settings kept between runs, in the "cyberlab" NVS namespace.
bool cl_fx_load(ClSettings* s);
void cl_fx_save(const ClSettings* s);
