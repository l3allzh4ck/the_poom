// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/**
 * @file menu_tether.c
 * @brief TETHER: two climbers on one rope, swinging right as far as they can.
 *
 * A line of rings hangs on chains from the top of the screen. Each climber
 * holds a ring while its button is held. Let go and the climber drops; once
 * the rope pulls tight it swings round its partner like a pendulum, and
 * holding the button again grabs any ring the hands pass. Then the partner
 * lets go and swings past in turn, and the pair works its way right. If both
 * let go together there is nothing to hang from and the run ends.
 *
 * The rope only pulls, never pushes: a climber inside the rope's reach falls
 * freely, and a swing that rises above its partner goes slack and flies until
 * the rope catches it again. When the rope snaps tight it keeps the sideways
 * speed and half of the jolt, so a short drop costs a little height.
 *
 * Rings are placed so that every next ring sits on the arc the back climber
 * will swing through after letting go from rest, no higher than that swing
 * can reach. Pressing a button in mid air away from any ring is a small kick
 * that adds speed to the swing, so a climber that has lost its swing can
 * always get it back.
 *
 * Birds fly in from the right and rocks fall from the top after a warning
 * mark. Either one knocks the climber it hits off its ring and stuns it for a
 * moment.
 *
 * The screen is fed over a 100 kHz I2C bus where only changed bytes are sent,
 * so the background stays black and only the rings, chains, climbers, rope
 * and hazards are drawn.
 */

#include "menu_tether.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Arduboy2.h"
#include "button_driver.h"
#include "buzzer.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "input_events.h"
#include "nvs.h"
#include "poom_sbus.h"

#define POOM_MENU_RESUME_TOPIC "poom/menu/resume"

#ifndef BUTTON_PRESS_DOWN
#define BUTTON_PRESS_DOWN (0U)
#endif
#ifndef BUTTON_PRESS_UP
#define BUTTON_PRESS_UP (1U)
#endif
#ifndef BUTTON_SINGLE_CLICK
#define BUTTON_SINGLE_CLICK (4U)
#endif

#define TT_TASK_STACK (6144U)
#define TT_TASK_PRIO (4U)
#define TT_QUEUE_DEPTH (16U)
#define TT_FRAME_MS (25U)

#define TT_SW (128)
#define TT_SH (64)

/* Rope and swing, in pixels and seconds. */
#define TT_ROPE (24.0f)
#define TT_G (620.0f)
#define TT_HANG (4.0f)       /* a climber's middle hangs this far under its hands */
#define TT_GRAB_R (6.0f)     /* hands this close to a ring grab it */
#define TT_SNAP_KEEP (0.5f)  /* share of the jolt's energy kept when the rope pulls tight */
#define TT_STEP_S (0.002f)   /* physics step */
#define TT_VMAX (240.0f)
#define TT_KICK (16.0f)      /* speed a mid-air press adds */
#define TT_KICK_MS (220U)

/* Rings. */
#define TT_BAR_MAX (24U)
#define TT_BAR_YMIN (12.0f)
#define TT_BAR_YMAX (32.0f)
#define TT_BAR_STEP_MIN (9.0f)   /* every ring is at least this far right of the last */
#define TT_BAR_RISE (12.0f)      /* most a ring sits above or below the last one */
#define TT_START_X (22.0f)
#define TT_START_Y (22.0f)
#define TT_START_GAP (21.0f)

/* Run. */
#define TT_PX_PER_M (8.0f)
#define TT_CAM_REAR (30.0f)  /* screen x of the back climber */
#define TT_GRACE_MS (150U)   /* both off a ring this long ends the run */
#define TT_FALL_MS (1300U)
#define TT_STUN_MS (700U)
#define TT_END_GUARD_MS (600U)

/* HARD grip. */
#define TT_STAM_DRAIN (0.2f) /* per second holding on: 5 s from full */
#define TT_STAM_FILL (0.5f)  /* per second off a ring */
#define TT_STAM_REGRAB (0.2f)

/* Hazards. */
#define TT_BIRD_MAX (4U)
#define TT_ROCK_MAX (3U)
#define TT_POOF_MAX (4U)
#define TT_BIRD_FROM_M (12U)
#define TT_ROCK_FROM_M (25U)
#define TT_ROCK_WARN_MS (1100U)
#define TT_HIT_D2 (22.0f)
#define TT_POOF_MS (240U)

#define TT_NVS_NS "tether"
#define TT_NVS_LEVEL "level"
#define TT_NVS_BEST0 "best0"
#define TT_NVS_BEST1 "best1"

#define TT_NO_BAR (-1)

typedef enum
{
    TT_SCREEN_MENU = 0,
    TT_SCREEN_PLAY,
    TT_SCREEN_END,
} tt_screen_t;

typedef enum
{
    TT_PHASE_READY = 0, /* waiting for both buttons */
    TT_PHASE_RUN,
    TT_PHASE_FALL,
} tt_phase_t;

typedef struct
{
    uint8_t button;
    uint8_t event;
    uint32_t ts_ms;
} tt_button_msg_t;

/* A ring, centre in world pixels. */
typedef struct
{
    float x;
    float y;
} tt_bar_t;

typedef struct
{
    float x; /* middle of the climber, world pixels */
    float y;
    float vx;
    float vy;
    float th; /* angle round the partner from straight down, radians */
    float om; /* rad/s */
    int16_t bar;
    bool taut;
    bool want;
    bool tired; /* HARD: let go from an empty grip, waits for a little back */
    uint32_t stun_until;
    uint32_t kick_ms;
    float stamina;
} tt_climber_t;

typedef struct
{
    float x;
    float y;
    float vx;
    float phase;
    bool on;
} tt_bird_t;

typedef struct
{
    float x;
    float y;
    float vy;
    uint32_t t0;
    uint8_t st; /* 0 off, 1 warning, 2 falling */
} tt_rock_t;

typedef struct
{
    float x;
    float y;
    uint32_t t0;
    bool on;
} tt_poof_t;

/* Climbers, 5x9, bit 4 = left column, row 4 is the middle. Row 0 is the
 * hands, which sit on the ring while holding; in the air the arms reach up
 * and the legs spread. The solid climber has a filled head and body, the
 * hollow one an open head and body. */
static const uint16_t s_hold_solid[9] = {0x11U, 0x11U, 0x0EU, 0x1FU, 0x0EU, 0x0EU, 0x0EU, 0x0AU, 0x0AU};
static const uint16_t s_hold_hollow[9] = {0x11U, 0x11U, 0x0EU, 0x1BU, 0x0EU, 0x0AU, 0x0EU, 0x0AU, 0x0AU};
static const uint16_t s_free_solid[9] = {0x00U, 0x11U, 0x0EU, 0x1FU, 0x0EU, 0x0EU, 0x0EU, 0x0AU, 0x11U};
static const uint16_t s_free_hollow[9] = {0x00U, 0x11U, 0x0EU, 0x1BU, 0x0EU, 0x0AU, 0x0EU, 0x0AU, 0x11U};

/* Bird 9x4, bit 8 = left column, head to the left, two wing beats. */
static const uint16_t s_bird[2][4] = {
    {0x183U, 0x044U, 0x0F8U, 0x000U},
    {0x000U, 0x0F8U, 0x044U, 0x183U},
};

/* Rock 5x5. */
static const uint16_t s_rock[5] = {0x0CU, 0x1EU, 0x1FU, 0x17U, 0x0EU};

static const char *const s_level_names[2] = {"NORMAL", "HARD"};

static TaskHandle_t s_task = NULL;

/* Buttons, kept up to date by the bus callback so a full queue never loses a
 * release. */
static volatile uint8_t s_held = 0U;
static volatile uint16_t s_presses[8];

/* Settings. */
static uint8_t s_level = 0U;
static uint32_t s_best[2] = {0U, 0U};

/* Round. */
static tt_bar_t s_bars[TT_BAR_MAX];
static uint8_t s_bar_n = 0U;
static tt_climber_t s_c[2];
static tt_bird_t s_birds[TT_BIRD_MAX];
static tt_rock_t s_rocks[TT_ROCK_MAX];
static tt_poof_t s_poofs[TT_POOF_MAX];
static tt_phase_t s_phase = TT_PHASE_READY;
static float s_cam = 0.0f;
static float s_progress = 0.0f;
static uint32_t s_both_free_ms = 0U;
static bool s_both_free = false;
static uint32_t s_phase_ms = 0U;
static uint32_t s_end_ms = 0U;
static uint32_t s_next_bird_ms = 0U;
static uint32_t s_next_rock_ms = 0U;
static bool s_swung = false;     /* hides the first hint after the first swing */
static bool s_new_best = false;
static uint16_t s_last_presses[2] = {0U, 0U};

static uint32_t tt_now_ms_(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

static uint32_t tt_rand_(uint32_t n)
{
    return (n == 0U) ? 0U : (esp_random() % n);
}

static float tt_frand_(void)
{
    return (float)(esp_random() & 0xFFFFU) / 65535.0f;
}

static void tt_beep_(uint32_t hz, uint32_t ms)
{
#if defined(PIN_NUM_BUZZER)
    buzzer_tone(hz, ms);
#else
    (void)hz;
    (void)ms;
#endif
}

static inline int tt_round_(float v)
{
    return (int)floorf(v + 0.5f);
}

static inline float tt_clampf_(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

/* ---- Settings --------------------------------------------------------- */

static void tt_load_settings_(void)
{
    nvs_handle_t h;
    uint8_t v = 0U;
    uint32_t b = 0U;
    if (nvs_open(TT_NVS_NS, NVS_READONLY, &h) != ESP_OK)
    {
        return;
    }
    if ((nvs_get_u8(h, TT_NVS_LEVEL, &v) == ESP_OK) && (v < 2U))
    {
        s_level = v;
    }
    if (nvs_get_u32(h, TT_NVS_BEST0, &b) == ESP_OK)
    {
        s_best[0] = b;
    }
    if (nvs_get_u32(h, TT_NVS_BEST1, &b) == ESP_OK)
    {
        s_best[1] = b;
    }
    nvs_close(h);
}

static void tt_save_settings_(void)
{
    nvs_handle_t h;
    if (nvs_open(TT_NVS_NS, NVS_READWRITE, &h) != ESP_OK)
    {
        return;
    }
    (void)nvs_set_u8(h, TT_NVS_LEVEL, s_level);
    (void)nvs_set_u32(h, TT_NVS_BEST0, s_best[0]);
    (void)nvs_set_u32(h, TT_NVS_BEST1, s_best[1]);
    (void)nvs_commit(h);
    nvs_close(h);
}

/* ---- Rings ------------------------------------------------------------ */

/* Highest point (smallest y) a climber reaches on the far side of its
 * partner after letting go from rest at (rx, ry), partner's middle at
 * (px, py). It drops straight down until the rope pulls tight, keeps the
 * sideways part of its speed and TT_SNAP_KEEP of the rest, then swings. */
static float tt_apex_y_(float rx, float ry, float px, float py)
{
    const float l = TT_ROPE;
    const float dx = rx - px;
    if (fabsf(dx) >= l)
    {
        return ry;
    }
    const float ys = py + sqrtf((l * l) - (dx * dx));
    if (ry >= ys)
    {
        return ry;
    }
    const float h = ys - ry;
    const float s2 = (dx * dx) / (l * l);
    return ys - (h * (s2 + (TT_SNAP_KEEP * (1.0f - s2))));
}

/* Adds the next ring on the arc the back climber swings through. */
static void tt_gen_next_(void)
{
    if ((s_bar_n < 2U) || (s_bar_n >= TT_BAR_MAX))
    {
        return;
    }
    const tt_bar_t *r = &s_bars[s_bar_n - 2U];
    const tt_bar_t *f = &s_bars[s_bar_n - 1U];
    const float px = f->x;
    const float py = f->y + TT_HANG;
    const float apex = tt_apex_y_(r->x, r->y + TT_HANG, px, py);

    /* Just inside the rope's reach from the front climber. */
    const float rn = TT_ROPE - 0.5f - (2.5f * tt_frand_());
    const float lim = sqrtf((rn * rn) - (TT_BAR_STEP_MIN * TT_BAR_STEP_MIN));

    /* Middle of a climber hanging from the new ring: no higher than the
     * swing reaches (less a margin inside the grab reach), on screen, and
     * not too far from the last ring's height. */
    float lo = apex - (TT_GRAB_R - 2.5f);
    float hi = TT_BAR_YMAX + TT_HANG;
    lo = fmaxf(lo, TT_BAR_YMIN + TT_HANG);
    lo = fmaxf(lo, py - lim);
    lo = fmaxf(lo, py - TT_BAR_RISE);
    hi = fminf(hi, py + lim);
    hi = fminf(hi, py + TT_BAR_RISE);

    float ny;
    if (lo <= hi)
    {
        /* Lean towards the high end so the line of rings does not sink. */
        const float t = tt_frand_();
        ny = lo + ((hi - lo) * t * t);
    }
    else
    {
        ny = hi;
    }
    const float dy = ny - py;
    const float step = sqrtf(fmaxf((rn * rn) - (dy * dy), TT_BAR_STEP_MIN * TT_BAR_STEP_MIN));

    s_bars[s_bar_n].x = px + step;
    s_bars[s_bar_n].y = ny - TT_HANG;
    ++s_bar_n;
}

/* Drops rings that have scrolled off to the left and adds new ones on the
 * right. */
static void tt_update_bars_(void)
{
    while ((s_bar_n > 3U) && (s_bars[0].x < (s_cam - 20.0f)) && (s_c[0].bar != 0) && (s_c[1].bar != 0))
    {
        (void)memmove(&s_bars[0], &s_bars[1], (size_t)(s_bar_n - 1U) * sizeof(s_bars[0]));
        --s_bar_n;
        for (int i = 0; i < 2; ++i)
        {
            if (s_c[i].bar > 0)
            {
                --s_c[i].bar;
            }
        }
    }
    while ((s_bar_n < TT_BAR_MAX) && (s_bars[s_bar_n - 1U].x < (s_cam + (float)TT_SW + 48.0f)))
    {
        tt_gen_next_();
    }
}

/* ---- Climbers --------------------------------------------------------- */

static void tt_hold_(tt_climber_t *c, int bar)
{
    c->bar = (int16_t)bar;
    c->x = s_bars[bar].x;
    c->y = s_bars[bar].y + TT_HANG;
    c->vx = 0.0f;
    c->vy = 0.0f;
    c->om = 0.0f;
    c->taut = false;
}

static void tt_let_go_(tt_climber_t *c)
{
    c->bar = TT_NO_BAR;
    c->vx = 0.0f;
    c->vy = 0.0f;
    c->om = 0.0f;
    c->taut = false;
}

/* Ring within reach of a free climber's hands, or TT_NO_BAR. A ring that
 * would leave the rope overstretched is out of reach. */
static int tt_reach_(const tt_climber_t *c, const tt_climber_t *p)
{
    const float hx = c->x;
    const float hy = c->y - TT_HANG;
    int best = TT_NO_BAR;
    float best_d2 = TT_GRAB_R * TT_GRAB_R;
    for (int i = 0; i < (int)s_bar_n; ++i)
    {
        if (i == p->bar)
        {
            continue;
        }
        const float dx = s_bars[i].x - hx;
        const float dy = s_bars[i].y - hy;
        const float d2 = (dx * dx) + (dy * dy);
        if (d2 > best_d2)
        {
            continue;
        }
        if (p->bar != TT_NO_BAR)
        {
            const float rx = s_bars[i].x - p->x;
            const float ry = (s_bars[i].y + TT_HANG) - p->y;
            if (((rx * rx) + (ry * ry)) > ((TT_ROPE + 1.0f) * (TT_ROPE + 1.0f)))
            {
                continue;
            }
        }
        best = i;
        best_d2 = d2;
    }
    return best;
}

static bool tt_can_grab_(const tt_climber_t *c, uint32_t now)
{
    if (c->bar != TT_NO_BAR || !c->want || ((int32_t)(now - c->stun_until) < 0))
    {
        return false;
    }
    return !((s_level == 1U) && c->tired);
}

/* One physics step for a climber that is not on a ring, round a partner
 * that is. */
static void tt_swing_(tt_climber_t *c, const tt_climber_t *p, float dt)
{
    const float l = TT_ROPE;
    if (c->taut)
    {
        c->om += -(TT_G / l) * sinf(c->th) * dt;
        const float wmax = TT_VMAX / l;
        c->om = tt_clampf_(c->om, -wmax, wmax);
        c->th += c->om * dt;
        const float s = sinf(c->th);
        const float k = cosf(c->th);
        c->x = p->x + (l * s);
        c->y = p->y + (l * k);
        c->vx = l * c->om * k;
        c->vy = -l * c->om * s;
        /* The rope goes slack when the swing is too slow to keep it tight. */
        if (((l * c->om * c->om) + (TT_G * k)) < 0.0f)
        {
            c->taut = false;
        }
        return;
    }

    c->vy += TT_G * dt;
    c->x += c->vx * dt;
    c->y += c->vy * dt;
    const float dx = c->x - p->x;
    const float dy = c->y - p->y;
    const float d2 = (dx * dx) + (dy * dy);
    if (d2 < (l * l))
    {
        return;
    }

    /* Rope pulls tight: keep the sideways speed and part of the jolt. */
    const float d = sqrtf(d2);
    const float th = atan2f(dx, dy);
    const float tx = cosf(th);
    const float ty = -sinf(th);
    const float vt = (c->vx * tx) + (c->vy * ty);
    const float vr = ((c->vx * dx) + (c->vy * dy)) / d;
    float e = vt * vt;
    if (vr > 0.0f)
    {
        e += TT_SNAP_KEEP * vr * vr;
    }
    float sp = sqrtf(e);
    if (fabsf(vt) < 0.001f)
    {
        sp = 0.0f;
    }
    c->om = ((vt >= 0.0f) ? sp : -sp) / l;
    c->th = th;
    c->taut = true;
    c->x = p->x + (l * sinf(th));
    c->y = p->y + (l * cosf(th));
    c->vx = l * c->om * cosf(th);
    c->vy = -l * c->om * sinf(th);
}

/* Both off their rings: they fall together, the rope keeping them in
 * reach of each other. */
static void tt_fall_pair_(float dt)
{
    for (int i = 0; i < 2; ++i)
    {
        s_c[i].vy += TT_G * dt;
        s_c[i].x += s_c[i].vx * dt;
        s_c[i].y += s_c[i].vy * dt;
        s_c[i].taut = false;
    }
    const float dx = s_c[1].x - s_c[0].x;
    const float dy = s_c[1].y - s_c[0].y;
    const float d = sqrtf((dx * dx) + (dy * dy));
    if (d > TT_ROPE)
    {
        const float nx = dx / d;
        const float ny = dy / d;
        const float half = 0.5f * (d - TT_ROPE);
        s_c[0].x += nx * half;
        s_c[0].y += ny * half;
        s_c[1].x -= nx * half;
        s_c[1].y -= ny * half;
        const float rel = ((s_c[1].vx - s_c[0].vx) * nx) + ((s_c[1].vy - s_c[0].vy) * ny);
        if (rel > 0.0f)
        {
            s_c[0].vx += nx * 0.5f * rel;
            s_c[0].vy += ny * 0.5f * rel;
            s_c[1].vx -= nx * 0.5f * rel;
            s_c[1].vy -= ny * 0.5f * rel;
        }
    }
}

/* Knocks a climber off its ring. */
static void tt_knock_(tt_climber_t *c, float kvx, float kvy, uint32_t now)
{
    if (c->bar != TT_NO_BAR)
    {
        tt_let_go_(c);
    }
    c->taut = false;
    c->vx += kvx;
    c->vy += kvy;
    c->stun_until = now + TT_STUN_MS;
    tt_beep_(260U, 30U);
}

/* ---- Hazards ---------------------------------------------------------- */

static uint32_t tt_metres_(void)
{
    const float m = (s_progress - TT_START_X) / TT_PX_PER_M;
    return (m > 0.0f) ? (uint32_t)m : 0U;
}

static void tt_poof_(float x, float y, uint32_t now)
{
    for (uint32_t i = 0U; i < TT_POOF_MAX; ++i)
    {
        if (!s_poofs[i].on)
        {
            s_poofs[i].on = true;
            s_poofs[i].x = x;
            s_poofs[i].y = y;
            s_poofs[i].t0 = now;
            return;
        }
    }
}

static void tt_spawn_(uint32_t now)
{
    const uint32_t m = tt_metres_();

    if ((m >= TT_BIRD_FROM_M) && ((int32_t)(now - s_next_bird_ms) >= 0))
    {
        for (uint32_t i = 0U; i < TT_BIRD_MAX; ++i)
        {
            if (!s_birds[i].on)
            {
                const float extra = fminf((float)m / 25.0f, 14.0f);
                s_birds[i].on = true;
                s_birds[i].x = s_cam + (float)TT_SW + 6.0f;
                s_birds[i].y = 10.0f + (float)tt_rand_(46U);
                s_birds[i].vx = -(16.0f + (float)tt_rand_(12U) + extra);
                s_birds[i].phase = tt_frand_() * 6.28f;
                break;
            }
        }
        const uint32_t base = (m > 340U) ? 1800U : (5200U - (m * 10U));
        s_next_bird_ms = now + base + tt_rand_(1600U);
    }

    if ((m >= TT_ROCK_FROM_M) && ((int32_t)(now - s_next_rock_ms) >= 0))
    {
        /* Over a ring ahead of the front climber, where the pair is heading. */
        const float front = fmaxf(s_c[0].x, s_c[1].x);
        int cand[TT_BAR_MAX];
        int nc = 0;
        for (int b = 0; b < (int)s_bar_n; ++b)
        {
            const float sx = s_bars[b].x - s_cam;
            if ((s_bars[b].x > (front + 4.0f)) && (sx > 40.0f) && (sx < (float)(TT_SW - 8)))
            {
                cand[nc++] = b;
            }
        }
        if (nc > 0)
        {
            for (uint32_t i = 0U; i < TT_ROCK_MAX; ++i)
            {
                if (s_rocks[i].st == 0U)
                {
                    const int b = cand[tt_rand_((uint32_t)nc)];
                    s_rocks[i].st = 1U;
                    s_rocks[i].x = s_bars[b].x - 6.0f + (float)tt_rand_(13U);
                    s_rocks[i].y = -4.0f;
                    s_rocks[i].vy = 0.0f;
                    s_rocks[i].t0 = now;
                    break;
                }
            }
        }
        const uint32_t base = (m > 375U) ? 2500U : (7000U - (m * 12U));
        s_next_rock_ms = now + base + tt_rand_(2000U);
    }
}

static bool tt_hits_(const tt_climber_t *c, float x, float y)
{
    const float dx = c->x - x;
    const float dy = (c->y + 1.0f) - y;
    return ((dx * dx) + (dy * dy)) < TT_HIT_D2;
}

static void tt_update_hazards_(uint32_t now, float dt)
{
    const bool live = (s_phase == TT_PHASE_RUN);

    for (uint32_t i = 0U; i < TT_BIRD_MAX; ++i)
    {
        tt_bird_t *b = &s_birds[i];
        if (!b->on)
        {
            continue;
        }
        b->x += b->vx * dt;
        b->phase += 9.0f * dt;
        if (b->x < (s_cam - 12.0f))
        {
            b->on = false;
            continue;
        }
        const float by = b->y + (2.0f * sinf(b->phase * 0.35f));
        for (int k = 0; live && (k < 2); ++k)
        {
            if (((int32_t)(now - s_c[k].stun_until) >= 0) && tt_hits_(&s_c[k], b->x, by))
            {
                tt_knock_(&s_c[k], -50.0f, -20.0f, now);
                tt_poof_(b->x, by, now);
                b->on = false;
                break;
            }
        }
    }

    for (uint32_t i = 0U; i < TT_ROCK_MAX; ++i)
    {
        tt_rock_t *r = &s_rocks[i];
        if (r->st == 1U)
        {
            if ((now - r->t0) >= TT_ROCK_WARN_MS)
            {
                r->st = 2U;
            }
            continue;
        }
        if (r->st != 2U)
        {
            continue;
        }
        r->vy += (TT_G * 0.6f) * dt;
        r->y += r->vy * dt;
        if (r->y > (float)(TT_SH + 6))
        {
            r->st = 0U;
            continue;
        }
        for (int k = 0; live && (k < 2); ++k)
        {
            if (((int32_t)(now - s_c[k].stun_until) >= 0) && tt_hits_(&s_c[k], r->x, r->y))
            {
                tt_knock_(&s_c[k], 0.0f, 60.0f, now);
                tt_poof_(r->x, r->y, now);
                r->st = 0U;
                break;
            }
        }
    }

    for (uint32_t i = 0U; i < TT_POOF_MAX; ++i)
    {
        if (s_poofs[i].on && ((now - s_poofs[i].t0) >= TT_POOF_MS))
        {
            s_poofs[i].on = false;
        }
    }
}

/* ---- Round ------------------------------------------------------------ */

static void tt_new_round_(uint32_t now)
{
    (void)memset(s_c, 0, sizeof(s_c));
    (void)memset(s_birds, 0, sizeof(s_birds));
    (void)memset(s_rocks, 0, sizeof(s_rocks));
    (void)memset(s_poofs, 0, sizeof(s_poofs));

    s_bars[0].x = TT_START_X;
    s_bars[0].y = TT_START_Y;
    s_bars[1].x = TT_START_X + TT_START_GAP;
    s_bars[1].y = TT_START_Y;
    s_bar_n = 2U;
    s_cam = 0.0f;
    tt_update_bars_();

    for (int i = 0; i < 2; ++i)
    {
        tt_hold_(&s_c[i], i);
        s_c[i].stamina = 1.0f;
    }
    s_progress = TT_START_X;
    s_phase = TT_PHASE_READY;
    s_phase_ms = now;
    s_both_free = false;
    s_swung = false;
    s_new_best = false;
    s_next_bird_ms = now;
    s_next_rock_ms = now + 2000U;
    s_last_presses[0] = s_presses[BUTTON_LEFT];
    s_last_presses[1] = s_presses[BUTTON_A];
}

static void tt_end_run_(uint32_t now)
{
    const uint32_t m = tt_metres_();
    s_end_ms = now;
    if (m > s_best[s_level])
    {
        s_best[s_level] = m;
        s_new_best = true;
        tt_save_settings_();
    }
}

static void tt_update_camera_(float dt)
{
    const float rear = fminf(s_c[0].x, s_c[1].x);
    const float target = rear - TT_CAM_REAR;
    if (target > s_cam)
    {
        float k = 5.0f * dt;
        if (k > 1.0f) k = 1.0f;
        s_cam += (target - s_cam) * k;
    }
    if ((rear - s_cam) < 6.0f)
    {
        s_cam = rear - 6.0f;
    }
}

/* Returns true when the run has ended. */
static bool tt_update_run_(uint32_t now, float dt)
{
    const uint8_t held = s_held;
    const uint16_t presses[2] = {s_presses[BUTTON_LEFT], s_presses[BUTTON_A]};
    uint16_t taps[2];
    for (int i = 0; i < 2; ++i)
    {
        taps[i] = (uint16_t)(presses[i] - s_last_presses[i]);
        s_last_presses[i] = presses[i];
    }
    s_c[0].want = (held & (1U << BUTTON_LEFT)) != 0U;
    s_c[1].want = (held & (1U << BUTTON_A)) != 0U;

    if (s_phase == TT_PHASE_READY)
    {
        if (s_c[0].want && s_c[1].want)
        {
            s_phase = TT_PHASE_RUN;
            s_phase_ms = now;
            s_next_bird_ms = now + 3000U;
            s_next_rock_ms = now + 5000U;
        }
        tt_update_hazards_(now, dt);
        return false;
    }

    if (s_phase == TT_PHASE_FALL)
    {
        const int steps = (int)ceilf(dt / TT_STEP_S);
        const float h = dt / (float)((steps > 0) ? steps : 1);
        for (int s = 0; s < steps; ++s)
        {
            tt_fall_pair_(h);
        }
        tt_update_hazards_(now, dt);
        return ((now - s_phase_ms) >= TT_FALL_MS) || ((s_c[0].y > (float)(TT_SH + 12)) && (s_c[1].y > (float)(TT_SH + 12)));
    }

    /* HARD grip. */
    if (s_level == 1U)
    {
        for (int i = 0; i < 2; ++i)
        {
            tt_climber_t *c = &s_c[i];
            if (c->bar != TT_NO_BAR)
            {
                c->stamina -= TT_STAM_DRAIN * dt;
                if (c->stamina <= 0.0f)
                {
                    c->stamina = 0.0f;
                    c->tired = true;
                    tt_let_go_(c);
                    tt_beep_(400U, 20U);
                }
            }
            else
            {
                c->stamina += TT_STAM_FILL * dt;
                if (c->stamina > 1.0f) c->stamina = 1.0f;
                if (c->stamina >= TT_STAM_REGRAB) c->tired = false;
            }
        }
    }

    bool grabbed[2] = {false, false};
    const int steps = (int)ceilf(dt / TT_STEP_S);
    const float h = dt / (float)((steps > 0) ? steps : 1);
    for (int s = 0; s < steps; ++s)
    {
        /* Grabs first, so a grab and a let-go in the same moment hand over. */
        for (int i = 0; i < 2; ++i)
        {
            tt_climber_t *c = &s_c[i];
            if (tt_can_grab_(c, now))
            {
                const int b = tt_reach_(c, &s_c[1 - i]);
                if (b != TT_NO_BAR)
                {
                    tt_hold_(c, b);
                    grabbed[i] = true;
                    tt_beep_(1800U, 8U);
                }
            }
        }
        for (int i = 0; i < 2; ++i)
        {
            if ((s_c[i].bar != TT_NO_BAR) && !s_c[i].want)
            {
                tt_let_go_(&s_c[i]);
                s_swung = true;
            }
        }

        if ((s_c[0].bar == TT_NO_BAR) && (s_c[1].bar == TT_NO_BAR))
        {
            if (!s_both_free)
            {
                s_both_free = true;
                s_both_free_ms = now;
            }
            tt_fall_pair_(h);
        }
        else
        {
            s_both_free = false;
            for (int i = 0; i < 2; ++i)
            {
                if (s_c[i].bar == TT_NO_BAR)
                {
                    tt_swing_(&s_c[i], &s_c[1 - i], h);
                }
            }
        }
    }

    /* A press in mid air with no ring in reach kicks the swing along. */
    for (int i = 0; i < 2; ++i)
    {
        tt_climber_t *c = &s_c[i];
        const tt_climber_t *p = &s_c[1 - i];
        if ((taps[i] == 0U) || grabbed[i] || (c->bar != TT_NO_BAR) || (p->bar == TT_NO_BAR) || !c->taut)
        {
            continue;
        }
        if (((now - c->kick_ms) < TT_KICK_MS) || ((int32_t)(now - c->stun_until) < 0))
        {
            continue;
        }
        c->kick_ms = now;
        const float dir = (fabsf(c->om) < 0.3f) ? 1.0f : ((c->om > 0.0f) ? 1.0f : -1.0f);
        c->om += dir * (TT_KICK / TT_ROPE);
        tt_beep_(900U, 6U);
    }

    if (s_both_free && ((now - s_both_free_ms) >= TT_GRACE_MS))
    {
        s_phase = TT_PHASE_FALL;
        s_phase_ms = now;
        tt_beep_(220U, 60U);
    }

    const float rear = fminf(s_c[0].x, s_c[1].x);
    if ((s_phase == TT_PHASE_RUN) && (rear > s_progress))
    {
        s_progress = rear;
    }

    tt_update_camera_(dt);
    tt_update_bars_();
    tt_spawn_(now);
    tt_update_hazards_(now, dt);
    return false;
}

/* ---- Drawing ---------------------------------------------------------- */

static inline void tt_px_(uint8_t *buf, int x, int y)
{
    if ((x >= 0) && (y >= 0) && (x < TT_SW) && (y < TT_SH))
    {
        buf[((unsigned)y >> 3) * ARDUBOY_WIDTH + (unsigned)x] |= (uint8_t)(1U << (y & 7));
    }
}

static void tt_sprite_(uint8_t *buf, int x0, int y0, const uint16_t *rows, int h, int w)
{
    for (int r = 0; r < h; ++r)
    {
        for (int c = 0; c < w; ++c)
        {
            if ((rows[r] >> (w - 1 - c)) & 1U)
            {
                tt_px_(buf, x0 + c, y0 + r);
            }
        }
    }
}

static void tt_draw_bars_(uint8_t *buf)
{
    for (int i = 0; i < (int)s_bar_n; ++i)
    {
        const int sx = tt_round_(s_bars[i].x - s_cam);
        const int sy = tt_round_(s_bars[i].y);
        if ((sx < -3) || (sx > (TT_SW + 3)))
        {
            continue;
        }
        /* Chain from the top, then a ring. */
        for (int y = 0; y < (sy - 2); y += 2)
        {
            tt_px_(buf, sx, y);
        }
        tt_px_(buf, sx - 1, sy - 2);
        tt_px_(buf, sx, sy - 2);
        tt_px_(buf, sx + 1, sy - 2);
        tt_px_(buf, sx - 2, sy - 1);
        tt_px_(buf, sx + 2, sy - 1);
        tt_px_(buf, sx - 2, sy);
        tt_px_(buf, sx + 2, sy);
        tt_px_(buf, sx - 2, sy + 1);
        tt_px_(buf, sx + 2, sy + 1);
        tt_px_(buf, sx - 1, sy + 2);
        tt_px_(buf, sx, sy + 2);
        tt_px_(buf, sx + 1, sy + 2);
    }
}

static void tt_draw_rope_(void)
{
    const float x0 = s_c[0].x - s_cam;
    const float y0 = s_c[0].y + 1.0f;
    const float x1 = s_c[1].x - s_cam;
    const float y1 = s_c[1].y + 1.0f;
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float d = sqrtf((dx * dx) + (dy * dy));
    if (d >= (TT_ROPE - 1.5f))
    {
        poom_arduboy_draw_line((int16_t)tt_round_(x0), (int16_t)tt_round_(y0), (int16_t)tt_round_(x1), (int16_t)tt_round_(y1), WHITE);
        return;
    }
    /* Slack rope sags. */
    const float sag = 0.5f * sqrtf((TT_ROPE * TT_ROPE) - (d * d));
    const float cx = (0.5f * (x0 + x1));
    const float cy = (0.5f * (y0 + y1)) + (2.0f * sag);
    int px = tt_round_(x0);
    int py = tt_round_(y0);
    for (int i = 1; i <= 8; ++i)
    {
        const float t = (float)i / 8.0f;
        const float u = 1.0f - t;
        const float bx = (u * u * x0) + (2.0f * u * t * cx) + (t * t * x1);
        const float by = (u * u * y0) + (2.0f * u * t * cy) + (t * t * y1);
        const int nx = tt_round_(bx);
        const int ny = tt_round_(by);
        poom_arduboy_draw_line((int16_t)px, (int16_t)py, (int16_t)nx, (int16_t)ny, WHITE);
        px = nx;
        py = ny;
    }
}

static void tt_draw_climbers_(uint8_t *buf, uint32_t now)
{
    for (int i = 0; i < 2; ++i)
    {
        const tt_climber_t *c = &s_c[i];
        if (((int32_t)(now - c->stun_until) < 0) && (((now / 90U) & 1U) == 0U))
        {
            continue;
        }
        const bool hold = (c->bar != TT_NO_BAR);
        const uint16_t *spr = (i == 0) ? (hold ? s_hold_solid : s_free_solid) : (hold ? s_hold_hollow : s_free_hollow);
        tt_sprite_(buf, tt_round_(c->x - s_cam) - 2, tt_round_(c->y) - 4, spr, 9, 5);
    }
}

static void tt_draw_hazards_(uint8_t *buf, uint32_t now)
{
    for (uint32_t i = 0U; i < TT_BIRD_MAX; ++i)
    {
        const tt_bird_t *b = &s_birds[i];
        if (b->on)
        {
            const float by = b->y + (2.0f * sinf(b->phase * 0.35f));
            const int f = ((int)(b->phase) & 1);
            tt_sprite_(buf, tt_round_(b->x - s_cam) - 4, tt_round_(by) - 2, s_bird[f], 4, 9);
        }
    }
    for (uint32_t i = 0U; i < TT_ROCK_MAX; ++i)
    {
        const tt_rock_t *r = &s_rocks[i];
        const int sx = tt_round_(r->x - s_cam);
        if (r->st == 1U)
        {
            /* Warning mark under the top edge where the rock will drop. */
            if (((now / 150U) & 1U) == 0U)
            {
                tt_px_(buf, sx - 2, 0);
                tt_px_(buf, sx + 2, 0);
                tt_px_(buf, sx - 1, 1);
                tt_px_(buf, sx + 1, 1);
                tt_px_(buf, sx, 2);
            }
        }
        else if (r->st == 2U)
        {
            tt_sprite_(buf, sx - 2, tt_round_(r->y) - 2, s_rock, 5, 5);
        }
    }
    for (uint32_t i = 0U; i < TT_POOF_MAX; ++i)
    {
        const tt_poof_t *p = &s_poofs[i];
        if (!p->on)
        {
            continue;
        }
        const int rad = 1 + (int)(((now - p->t0) * 4U) / TT_POOF_MS);
        const int sx = tt_round_(p->x - s_cam);
        const int sy = tt_round_(p->y);
        tt_px_(buf, sx - rad, sy);
        tt_px_(buf, sx + rad, sy);
        tt_px_(buf, sx, sy - rad);
        tt_px_(buf, sx, sy + rad);
        tt_px_(buf, sx - rad + 1, sy - rad + 1);
        tt_px_(buf, sx + rad - 1, sy - rad + 1);
        tt_px_(buf, sx - rad + 1, sy + rad - 1);
        tt_px_(buf, sx + rad - 1, sy + rad - 1);
    }
}

static void tt_draw_dot_(int x, int y, bool solid)
{
    if (solid)
    {
        poom_arduboy_fill_rect((int16_t)x, (int16_t)y, 3, 3, WHITE);
    }
    else
    {
        poom_arduboy_draw_rect((int16_t)x, (int16_t)y, 3, 3, WHITE);
    }
}

static void tt_draw_hud_(uint32_t now, uint32_t fps)
{
    char line[16];
    (void)snprintf(line, sizeof(line), "%luM", (unsigned long)tt_metres_());
    const int w = poom_arduboy_tiny_text_width(line);
    poom_arduboy_fill_rect(0, 0, (int16_t)(w + 2), 7, BLACK);
    poom_arduboy_draw_tiny_text(1, 1, line, WHITE);

    if (s_level == 1U)
    {
        /* Grip bars: solid climber on top, hollow below. */
        poom_arduboy_fill_rect(TT_SW - 20, 0, 20, 11, BLACK);
        for (int i = 0; i < 2; ++i)
        {
            const int y = 1 + (i * 5);
            tt_draw_dot_(TT_SW - 19, y, i == 0);
            const bool low = (s_c[i].stamina < 0.25f);
            if (!low || (((now / 150U) & 1U) == 0U))
            {
                poom_arduboy_draw_rect(TT_SW - 15, (int16_t)y, 14, 3, WHITE);
                const int fill = (int)(12.0f * s_c[i].stamina);
                if (fill > 0)
                {
                    poom_arduboy_draw_fast_hline(TT_SW - 14, (int16_t)(y + 1), (int16_t)fill, WHITE);
                }
            }
        }
    }

    if (s_phase == TT_PHASE_READY)
    {
        poom_arduboy_fill_rect(10, 44, 108, 18, BLACK);
        poom_arduboy_draw_tiny_text(30, 46, "HOLD LEFT AND A", WHITE);
        poom_arduboy_draw_tiny_text(12, 54, "LEFT: SOLID   A: HOLLOW", WHITE);
    }
    else if ((s_phase == TT_PHASE_RUN) && !s_swung)
    {
        poom_arduboy_fill_rect(14, 50, 100, 8, BLACK);
        poom_arduboy_draw_tiny_text(16, 51, "LET GO OF LEFT TO SWING", WHITE);
    }

    (void)snprintf(line, sizeof(line), "%lu", (unsigned long)((fps > 99U) ? 99U : fps));
    poom_arduboy_fill_rect(TT_SW - 9, TT_SH - 7, 9, 7, BLACK);
    poom_arduboy_draw_tiny_text(TT_SW - 8, TT_SH - 6, line, WHITE);
}

static void tt_draw_play_(uint32_t now, uint32_t fps)
{
    uint8_t *buf = poom_arduboy_get_buffer();
    poom_arduboy_clear();
    tt_draw_bars_(buf);
    tt_draw_rope_();
    tt_draw_climbers_(buf, now);
    tt_draw_hazards_(buf, now);
    tt_draw_hud_(now, fps);
}

static void tt_draw_end_(uint32_t now, uint32_t fps)
{
    char line[22];
    tt_draw_play_(now, fps);
    poom_arduboy_fill_rect(10, 12, 108, 40, BLACK);
    poom_arduboy_draw_rect(11, 13, 106, 38, WHITE);
    poom_arduboy_set_text_size(1);

    (void)snprintf(line, sizeof(line), "FELL AT %luM", (unsigned long)tt_metres_());
    int w = (int)strlen(line) * 6;
    poom_arduboy_set_cursor((int16_t)((TT_SW - w) / 2), 17);
    (void)poom_arduboy_print(line);

    if (s_new_best)
    {
        (void)snprintf(line, sizeof(line), "NEW BEST");
    }
    else
    {
        (void)snprintf(line, sizeof(line), "BEST %luM", (unsigned long)s_best[s_level]);
    }
    w = (int)strlen(line) * 6;
    poom_arduboy_set_cursor((int16_t)((TT_SW - w) / 2), 28);
    (void)poom_arduboy_print(line);

    poom_arduboy_set_cursor(22, 40);
    (void)poom_arduboy_print("A:AGAIN B:MENU");
}

static void tt_draw_menu_(void)
{
    char line[24];
    poom_arduboy_clear();
    poom_arduboy_set_text_size(1);
    poom_arduboy_set_cursor(2, 1);
    (void)poom_arduboy_print("TETHER");
    poom_arduboy_fill_rect(0, 0, ARDUBOY_WIDTH, 10, INVERT);

    (void)snprintf(line, sizeof(line), "< %s >", s_level_names[s_level]);
    poom_arduboy_set_cursor(2, 13);
    (void)poom_arduboy_print(line);
    (void)snprintf(line, sizeof(line), "BEST %luM", (unsigned long)s_best[s_level]);
    poom_arduboy_set_cursor(2, 23);
    (void)poom_arduboy_print(line);

    /* Two climbers on a rope, as a picture. */
    uint8_t *buf = poom_arduboy_get_buffer();
    tt_sprite_(buf, 92, 14, s_hold_solid, 9, 5);
    tt_sprite_(buf, 110, 20, s_free_hollow, 9, 5);
    poom_arduboy_draw_line(94, 19, 112, 25, WHITE);

    poom_arduboy_draw_tiny_text(0, 34, "HOLD: GRIP    LET GO: SWING", WHITE);
    poom_arduboy_draw_tiny_text(0, 41, "TAP IN MID AIR: KICK", WHITE);
    poom_arduboy_draw_tiny_text(0, 48, "LEFT: SOLID    A: HOLLOW", WHITE);
    poom_arduboy_set_cursor(0, 56);
    (void)poom_arduboy_print("A:PLAY  B:EXIT");
    poom_arduboy_display();
}

/* ---- App task --------------------------------------------------------- */

static void tt_button_cb_(const poom_sbus_msg_t *msg, void *user_ctx)
{
    tt_button_msg_t m;
    QueueHandle_t q = (QueueHandle_t)user_ctx;
    if ((msg == NULL) || (msg->len < sizeof(button_event_msg_t)) || (q == NULL))
    {
        return;
    }
    (void)memcpy(&m, msg->data, sizeof(m));
    if (m.button >= 8U)
    {
        return;
    }
    const uint8_t bit = (uint8_t)(1U << m.button);
    switch (m.event)
    {
        case BUTTON_PRESS_DOWN:
            s_held |= bit;
            s_presses[m.button] = (uint16_t)(s_presses[m.button] + 1U);
            break;
        case BUTTON_LONG_PRESS_START:
        case BUTTON_LONG_PRESS_HOLD:
            s_held |= bit;
            break;
        case BUTTON_PRESS_UP:
        case BUTTON_LONG_PRESS_UP:
            s_held &= (uint8_t)~bit;
            break;
        default:
            break;
    }
    /* Only the events the menus act on go through the queue. */
    if ((m.event == BUTTON_PRESS_DOWN) || (m.event == BUTTON_SINGLE_CLICK))
    {
        (void)xQueueSend(q, &m, 0);
    }
}

static void tt_finish_(QueueHandle_t q)
{
    if (q != NULL)
    {
        (void)poom_sbus_unsubscribe_cb("input/button", tt_button_cb_, q);
        vQueueDelete(q);
    }
    s_task = NULL;
    const uint8_t token = 1U;
    (void)poom_sbus_publish(POOM_MENU_RESUME_TOPIC, &token, sizeof(token), 0U);
    vTaskDelete(NULL);
}

static void tt_task_(void *arg)
{
    (void)arg;

    QueueHandle_t q = xQueueCreate(TT_QUEUE_DEPTH, sizeof(tt_button_msg_t));
    s_held = 0U;
    if ((q == NULL) || !poom_sbus_subscribe_cb("input/button", tt_button_cb_, q))
    {
        if (q != NULL)
        {
            vQueueDelete(q);
        }
        tt_finish_(NULL);
        return;
    }

#if defined(PIN_NUM_BUZZER)
    buzzer_init(PIN_NUM_BUZZER);
#endif
    tt_load_settings_();
    const uint8_t saved_level = s_level;

    tt_screen_t screen = TT_SCREEN_MENU;
    bool quit = false;
    uint32_t last = tt_now_ms_();
    uint32_t fps_t0 = last;
    uint32_t fps_frames = 0U;
    uint32_t fps = 0U;
    (void)xQueueReset(q);

    while (!quit)
    {
        const uint32_t frame_start = tt_now_ms_();

        tt_button_msg_t b;
        while (xQueueReceive(q, &b, 0) == pdPASS)
        {
            if (screen == TT_SCREEN_MENU)
            {
                if ((b.event == BUTTON_PRESS_DOWN) && ((b.button == BUTTON_LEFT) || (b.button == BUTTON_RIGHT)))
                {
                    s_level = (uint8_t)(1U - s_level);
                }
                else if (b.event == BUTTON_SINGLE_CLICK)
                {
                    if (b.button == BUTTON_A)
                    {
                        tt_new_round_(tt_now_ms_());
                        screen = TT_SCREEN_PLAY;
                    }
                    else if (b.button == BUTTON_B)
                    {
                        quit = true;
                    }
                }
            }
            else if (b.event == BUTTON_SINGLE_CLICK)
            {
                if (b.button == BUTTON_B)
                {
                    screen = TT_SCREEN_MENU;
                }
                else if ((b.button == BUTTON_A) && (screen == TT_SCREEN_END) &&
                         ((tt_now_ms_() - s_end_ms) >= TT_END_GUARD_MS))
                {
                    tt_new_round_(tt_now_ms_());
                    screen = TT_SCREEN_PLAY;
                }
            }
        }
        if (quit)
        {
            break;
        }

        const uint32_t now = tt_now_ms_();
        float dt = (float)(now - last) / 1000.0f;
        last = now;
        if (dt > 0.05f) dt = 0.05f;

        if (screen == TT_SCREEN_MENU)
        {
            tt_draw_menu_();
        }
        else
        {
            if (screen == TT_SCREEN_PLAY)
            {
                if (tt_update_run_(now, dt))
                {
                    tt_end_run_(now);
                    screen = TT_SCREEN_END;
                }
            }
            if (screen == TT_SCREEN_END)
            {
                tt_draw_end_(now, fps);
            }
            else
            {
                tt_draw_play_(now, fps);
            }
            poom_arduboy_display();
        }

        ++fps_frames;
        if ((now - fps_t0) >= 1000U)
        {
            fps = (fps_frames * 1000U) / (now - fps_t0);
            fps_frames = 0U;
            fps_t0 = now;
        }

        const uint32_t used = tt_now_ms_() - frame_start;
        vTaskDelay(pdMS_TO_TICKS((used < TT_FRAME_MS) ? (TT_FRAME_MS - used) : 1U));
    }

    if (s_level != saved_level)
    {
        tt_save_settings_();
    }
    tt_finish_(q);
}

void menu_tether_show(void)
{
    if (s_task != NULL)
    {
        return;
    }
    if (xTaskCreate(tt_task_, "tether", TT_TASK_STACK, NULL, TT_TASK_PRIO, &s_task) != pdPASS)
    {
        s_task = NULL;
        const uint8_t token = 1U;
        (void)poom_sbus_publish(POOM_MENU_RESUME_TOPIC, &token, sizeof(token), 0U);
    }
}
