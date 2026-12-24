// SPDX-License-Identifier: MIT
/**
 * @file hp_game.h
 * @brief HOT POTATO rules: who holds the potato, the throw in the air, the
 *        hidden fuse and the blast. No hardware here, so it also runs on a PC.
 *
 * Player 0 is the POOM that runs the game (the one with the lower Wi-Fi
 * address), player 1 is the other one. Only player 0 knows the fuse.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Fuse: random, at least HP_FUSE_MIN_MS and at most HP_FUSE_MAX_MS (45 s). */
#define HP_FUSE_MIN_MS (10000U)
#define HP_FUSE_MAX_MS (45000U)

/* Round start: 3, 2, 1, then play. */
#define HP_READY_MS (1800U)

/* A throw, counted from the A press (both POOMs use the same clock). */
#define HP_WIND_MS       (90U)   /* squash before the throw */
#define HP_LIFT_MS       (160U)  /* stretch, then it leaves */
#define HP_ARC_STEP_MS   (60U)   /* one frame of the arc */
#define HP_ARC_FRAMES    (8U)
#define HP_INCOMING_MS   (400U)  /* it shows up on the catcher's screen */
#define HP_CATCH_MS      (880U)  /* it lands: now the catcher holds it */
#define HP_LAND_END_MS   (970U)  /* squash on landing */
#define HP_BOUNCE_END_MS (1050U) /* little bounce back */
#define HP_CAN_THROW_MS  (980U)  /* the catcher can throw it on from here */
#define HP_CAUGHT_MSG_MS (1500U) /* "CAUGHT IT!" stays up until here */

/* Blast, counted from the moment the fuse runs out in someone's hands. */
#define HP_UHOH_MS      (600U)  /* it shakes, swells and glows */
#define HP_FLASH_END_MS (660U)
#define HP_BURST_END_MS (900U)  /* spiky burst grows */
#define HP_DEBRIS_STEP_MS (70U)
#define HP_DEBRIS_FRAMES  (10U)
#define HP_BOOM_CARD_MS (1600U) /* "BOOM!" / "SAFE!" cards */
#define HP_AGAIN_MS     (3000U) /* A starts the next round from here */

#define HP_NOBODY (0xFFU)

typedef enum
{
    HP_PH_READY = 0,
    HP_PH_PLAY = 1,
    HP_PH_BOOM = 2,
} hp_phase_t;

typedef struct
{
    uint8_t phase;    /* hp_phase_t */
    uint8_t holder;   /* who has it, or who it is flying to */
    uint8_t flying;   /* 1 while it is in the air */
    uint8_t thrower;  /* who threw it last, HP_NOBODY at round start */
    uint8_t loser;    /* in HP_PH_BOOM: who it blew up on */
    uint8_t round;    /* counts up every round */
    uint8_t passes;   /* throws this round */
    uint32_t phase_t0;
    uint32_t flight_t0;
    uint32_t fuse_ms; /* only the POOM that runs the game knows it */
} hp_t;

/** Random number source (esp_random on the POOM). */
uint32_t hp_rand_u32(void);

/** Starts a round; @p starter holds the potato first. */
void hp_new_round(hp_t *g, uint32_t now, uint8_t starter);

/** True if @p player may throw right now. */
bool hp_can_throw(const hp_t *g, uint8_t player, uint32_t now);

/**
 * An A press from @p player. Throws the potato if they hold it.
 * @return true if a throw started.
 */
bool hp_press(hp_t *g, uint8_t player, uint32_t now);

/** Moves time on: round start, the catch and the fuse. Call every frame. */
void hp_step(hp_t *g, uint32_t now);

/** True once a finished round can be started again with A. */
bool hp_can_restart(const hp_t *g, uint32_t now);

#ifdef __cplusplus
}
#endif
