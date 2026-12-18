/*
 * SPDX-License-Identifier: MIT
 *
 * POOM side of the Pocket Rocket port: screen, buttons, frame timing, exit.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define PR_SCREEN_BYTES (1024U)

#ifdef __cplusplus
extern "C" {
#endif

/* Buttons held now, as Arduboy button bits. */
uint8_t pr_buttons(void);

/* Shows a 128x64 Arduboy-layout frame. If the screen is still busy with the
 * previous frame this one is skipped, so the game keeps its speed. */
void pr_display(const uint8_t *frame);

void pr_set_frame_rate(uint8_t fps);

/* True once per frame; otherwise waits a little and returns false. */
bool pr_next_frame(void);

/* Pocket Rocket's setup() and loop(), wrapped in pr_glue.cpp. */
void pr_game_setup(void);
void pr_game_loop(void);

#ifdef __cplusplus
}
#endif
