// SPDX-License-Identifier: MIT
/**
 * @file tether_game.h
 * @brief TETHER game state and rules. No hardware here, so the same code runs
 *        on the POOM and in the host tests.
 *
 * World units are the old TETHER pixels; the screen shows them TG_ZOOM times
 * bigger, with a camera that follows the pair sideways and up and down.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define TG_SW (128)
#define TG_SH (64)
#define TG_ZOOM (1.25f)
#define TG_VIEW_W ((float)TG_SW / TG_ZOOM)
#define TG_VIEW_H ((float)TG_SH / TG_ZOOM)

/* Rope and swing, in world units and seconds (same as the first TETHER). */
#define TG_ROPE (24.0f)
#define TG_G (620.0f)
#define TG_HANG (10.0f)      /* a climber's middle hangs this far under its hands */
#define TG_GRAB_R (6.0f)     /* hands this close to a ring grab it */
#define TG_SNAP_KEEP (0.5f)
#define TG_STEP_S (0.002f)
#define TG_VMAX (240.0f)
#define TG_KICK (16.0f)
#define TG_KICK_MS (220U)

#define TG_BAR_MAX (24U)
#define TG_BAR_YMIN (12.0f)
#define TG_BAR_YMAX (32.0f)
#define TG_BAR_STEP_MIN (9.0f)
#define TG_BAR_RISE (12.0f)
#define TG_START_X (22.0f)
#define TG_START_Y (22.0f)
#define TG_START_GAP (21.0f)

#define TG_PX_PER_M (8.0f)
#define TG_CAM_REAR (24.0f)  /* world units from the left edge to the back climber */
#define TG_GRACE_MS (150U)
#define TG_FALL_MS (1500U)
#define TG_STUN_MS (700U)
#define TG_END_GUARD_MS (600U)

#define TG_STAM_DRAIN (0.2f)
#define TG_STAM_FILL (0.5f)
#define TG_STAM_REGRAB (0.2f)

#define TG_BIRD_MAX (4U)
#define TG_ROCK_MAX (3U)
#define TG_POOF_MAX (4U)
#define TG_BIRD_FROM_M (12U)
#define TG_ROCK_FROM_M (25U)
#define TG_BIRD_WARN_MS (1000U)
#define TG_ROCK_WARN_MS (1100U)
#define TG_POOF_MS (420U)

#define TG_NO_BAR (-1)

#define TG_SFX_MAX (8U)

typedef enum
{
    TG_SFX_GRAB = 1,
    TG_SFX_KICK,
    TG_SFX_HIT,
    TG_SFX_TIRED,
    TG_SFX_FALL,
    TG_SFX_START,
} tg_sfx_t;

typedef enum
{
    TG_PHASE_READY = 0, /* waiting for both climbers to hold */
    TG_PHASE_RUN,
    TG_PHASE_FALL,
    TG_PHASE_END,
} tg_phase_t;

typedef struct
{
    float x;
    float y;
} tg_bar_t;

typedef struct
{
    float x; /* middle of the climber */
    float y;
    float vx;
    float vy;
    float th;
    float om;
    int16_t bar;
    bool taut;
    bool want;
    bool tired;
    uint32_t stun_until;
    uint32_t kick_ms;
    float stamina;
} tg_climber_t;

typedef struct
{
    float x;
    float y;     /* centre of the flight line */
    float vx;
    float phase; /* wing beat and bob */
    uint32_t t0;
    uint8_t st;  /* 0 off, 1 warning at the right edge, 2 flying */
} tg_bird_t;

typedef struct
{
    float x;
    float y;
    float vy;
    uint32_t t0;
    uint8_t st; /* 0 off, 1 shaking in the canopy, 2 falling */
} tg_rock_t;

typedef struct
{
    float x;
    float y;
    uint32_t t0;
    bool on;
} tg_poof_t;

typedef struct
{
    uint8_t level; /* 0 NORMAL, 1 HARD */
    tg_phase_t phase;
    tg_bar_t bars[TG_BAR_MAX];
    uint8_t bar_n;
    tg_climber_t c[2];
    tg_bird_t birds[TG_BIRD_MAX];
    tg_rock_t rocks[TG_ROCK_MAX];
    tg_poof_t poofs[TG_POOF_MAX];
    float camx;
    float camy;
    float progress;
    uint32_t phase_ms;
    uint32_t end_ms;
    uint32_t both_free_ms;
    bool both_free;
    bool swung;
    bool new_best;
    uint32_t best;       /* best of this level, metres */
    uint32_t meters;     /* shown distance */
    uint32_t next_bird_ms;
    uint32_t next_rock_ms;
    uint8_t sfx[TG_SFX_MAX]; /* sound events, newest at sfx_head - 1 */
    uint8_t sfx_head;
} tg_t;

/** Random numbers, provided by the platform. */
uint32_t tg_rand_u32(void);

void tg_new_round(tg_t *g, uint32_t now);

/**
 * Moves the game on by dt seconds.
 * @param want  whether each climber's button is held
 * @param taps  presses of each climber's button since the last call
 * @return true on the frame the run ends (both fell)
 */
bool tg_step(tg_t *g, uint32_t now, float dt, const bool want[2], const uint16_t taps[2]);

/** Ring a free climber would grab now (used to mark it), or TG_NO_BAR. */
int tg_reach(const tg_t *g, int who, float radius);

/** Distance in metres. */
uint32_t tg_metres(const tg_t *g);
