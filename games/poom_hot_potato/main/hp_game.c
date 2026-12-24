// SPDX-License-Identifier: MIT
/**
 * @file hp_game.c
 * @brief HOT POTATO rules.
 *
 * A throw takes HP_CATCH_MS from the A press to the catch. The fuse keeps
 * burning while the potato is in the air; if it runs out then, the potato
 * blows up as it lands in the catcher's hands, because the catcher is the one
 * left holding it.
 */
#include "hp_game.h"

static inline uint8_t other_(uint8_t p)
{
    return (uint8_t)(p ? 0U : 1U);
}

void hp_new_round(hp_t *g, uint32_t now, uint8_t starter)
{
    const uint8_t round = (uint8_t)(g->round + 1U);
    g->phase = (uint8_t)HP_PH_READY;
    g->holder = (uint8_t)(starter ? 1U : 0U);
    g->flying = 0U;
    g->thrower = HP_NOBODY;
    g->loser = HP_NOBODY;
    g->round = round;
    g->passes = 0U;
    g->phase_t0 = now;
    g->flight_t0 = now;
    g->fuse_ms = HP_FUSE_MIN_MS + (hp_rand_u32() % (HP_FUSE_MAX_MS - HP_FUSE_MIN_MS + 1U));
}

bool hp_can_throw(const hp_t *g, uint8_t player, uint32_t now)
{
    if ((g->phase != (uint8_t)HP_PH_PLAY) || g->flying || (g->holder != player))
    {
        return false;
    }
    if (g->thrower == HP_NOBODY)
    {
        return true; /* round start: the starter can throw straight away */
    }
    return (now - g->flight_t0) >= HP_CAN_THROW_MS;
}

bool hp_press(hp_t *g, uint8_t player, uint32_t now)
{
    if (!hp_can_throw(g, player, now))
    {
        return false;
    }
    g->thrower = player;
    g->holder = other_(player);
    g->flying = 1U;
    g->flight_t0 = now;
    if (g->passes < 255U)
    {
        g->passes++;
    }
    return true;
}

static void boom_(hp_t *g, uint32_t now)
{
    g->phase = (uint8_t)HP_PH_BOOM;
    g->loser = g->holder;
    g->flying = 0U;
    g->phase_t0 = now;
}

void hp_step(hp_t *g, uint32_t now)
{
    switch ((hp_phase_t)g->phase)
    {
    case HP_PH_READY:
        if ((now - g->phase_t0) >= HP_READY_MS)
        {
            g->phase = (uint8_t)HP_PH_PLAY;
            g->phase_t0 = now;
        }
        break;
    case HP_PH_PLAY:
    {
        if (g->flying && ((now - g->flight_t0) >= HP_CATCH_MS))
        {
            g->flying = 0U; /* caught */
        }
        const bool fuse_out = (now - g->phase_t0) >= g->fuse_ms;
        if (fuse_out && !g->flying)
        {
            boom_(g, now);
        }
        break;
    }
    case HP_PH_BOOM:
    default:
        break;
    }
}

bool hp_can_restart(const hp_t *g, uint32_t now)
{
    return (g->phase == (uint8_t)HP_PH_BOOM) && ((now - g->phase_t0) >= HP_AGAIN_MS);
}
