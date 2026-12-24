// SPDX-License-Identifier: MIT
/**
 * @file hp_draw.h
 * @brief HOT POTATO screens, drawn straight into the 128x64 1-bit buffer
 *        (Arduboy page layout: byte = (y / 8) * 128 + x, bit = y % 8).
 */
#pragma once

#include <stdint.h>

#include "hp_game.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HP_SW (128)
#define HP_SH (64)

/** Points the drawing at the screen buffer and clears it. */
void hp_draw_begin(uint8_t *buf);

/** The game as player @p me (0 or 1) sees it. */
void hp_draw_game(const hp_t *g, uint8_t me, uint32_t now);

/** Title screen. */
void hp_draw_title(uint32_t now);

/** A message screen with up to three lines (NULL to skip a line). */
void hp_draw_message(uint32_t now, const char *head, const char *l1, const char *l2);

#ifdef __cplusplus
}
#endif
