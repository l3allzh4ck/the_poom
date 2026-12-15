// SPDX-License-Identifier: MIT
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "tether_game.h"

typedef struct
{
    bool two;          /* two POOMs */
    int me;            /* climber this POOM controls, or -1 in solo */
    uint32_t fps;      /* 0 hides the counter */
} td_opts_t;

/** Game view: jungle, rings, rope, climbers, hazards and the distance. */
void td_play(const tg_t *g, uint32_t now, const td_opts_t *o);

/** Box over the game view after a fall. */
void td_end_box(const tg_t *g, uint32_t now, const td_opts_t *o);

/** Title screen. row: 0 SOLO, 1 2 POOMS, 2 level. */
void td_title(uint32_t now, int row, uint8_t level, uint32_t best);

/** Plain screen with up to three centred lines over a dark jungle. */
void td_message(uint32_t now, const char *l1, const char *l2, const char *l3);
