// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/**
 * @file menu_shadow_tag.c
 * @brief SHADOW TAG: tilt-ball hide and seek in the dark.
 *
 * The world is 192x96 pixels (one and a half screens each way), and the
 * camera keeps your ball in the middle of the 128x64 OLED. The OLED is fed over a 100 kHz I2C bus,
 * where a full frame takes about 90 ms but only the bytes that changed are
 * sent. So every pattern (the faint floor dots, the hatching inside walls,
 * the dithered light) is tied to the screen, not to the world. With the ball
 * held in the middle, the light circle stays put on screen and only the
 * walls and their shadows move, which keeps each frame small.
 *
 * Walls live on a 4 pixel block grid: boxes, straight walls, corners and
 * rooms with wide doorways, placed at random each round with at least 16
 * pixels (three ball widths) of floor between any two of them.
 *
 * The light is worked out per pixel: a floor pixel inside the light radius is
 * lit when the straight line from the light to it meets no wall, and its
 * brightness falls off with distance through a 4x4 ordered dither. Pixels the
 * walls hide stay dark, which gives the hard shadows. In FIND the walls
 * themselves only show where the light reaches them; in HIDE you know the
 * map, so they always show.
 *
 * The computer ball walks a grid of nodes 8 pixels apart with a
 * breadth-first distance map.
 */

#include "menu_shadow_tag.h"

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
#include "poom_imu_stream.h"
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

#define ST_TASK_STACK (6144U)
#define ST_TASK_PRIO (4U)
#define ST_QUEUE_DEPTH (12U)
#define ST_FRAME_MS (25U)

/* Screen and world, in pixels. */
#define ST_SW (128)
#define ST_SH (64)
#define ST_WW (192)
#define ST_WH (96)

/* Wall blocks: 4x4 pixels, 48x24 of them, one uint64_t per row. */
#define ST_BLK_SHIFT (2)
#define ST_BW (48)
#define ST_BH (24)

/* Placement, in blocks. */
#define ST_GAP (4)       /* floor kept between pieces and to the border: 16 px */
#define ST_DOOR (5)      /* room doorways: 20 px */
#define ST_MAX_PIECES (16U)
#define ST_GEN_TRIES (24)

/* Navigation grid for the computer ball: nodes every 8 px. */
#define ST_NAV_NX (24)
#define ST_NAV_NY (12)
#define ST_NAV_SP (8)
#define ST_NAV_OFF (4)
#define ST_NAV_MAX (ST_NAV_NX * ST_NAV_NY)
#define ST_NAV_E (0x01U)
#define ST_NAV_S (0x02U)
#define ST_NAV_OK (0x10U)
#define ST_NO_NODE (-1)

/* Light. */
#define ST_R_MAX (30)
#define ST_R_FIND (27)
#define ST_R_HIDE (25)

/* Ball physics, in pixels and seconds. */
#define ST_ACCEL (420.0f) /* per g of tilt */
#define ST_BRAKE (2.2f)  /* extra push while tilting against the roll */
#define ST_DRAG (4.0f)
#define ST_VMAX (75.0f)
#define ST_DEADZONE (0.04f)
#define ST_BUTTON_G (0.45f) /* arrows held stand in for this much tilt */
#define ST_TAG_D2 (25.0f)
#define ST_NUDGE (2)     /* pixels the ball may slip sideways round a corner */

/* Computer ball. */
#define ST_FLEE_SPEED (24.0f)
#define ST_PATROL_SPEED (18.0f)
#define ST_CHASE_SPEED (28.0f)
#define ST_FLEE_HOLD_MS (2500U)
#define ST_REPLAN_MS (300U)
#define ST_HIDE_GRACE_MS (3000U)
#define ST_HIDE_SURVIVE_MS (60000U)
#define ST_SPOT_LIMIT_MS (700.0f)

#define ST_NVS_NS "shadow_tag"
#define ST_NVS_KEY "tilt"
#define ST_TILT_DEFAULT (1U)

#define ST_MENU_ROWS (2U)

typedef enum
{
    ST_MODE_FIND = 0,
    ST_MODE_HIDE,
} st_mode_t;

typedef enum
{
    ST_SCREEN_MENU = 0,
    ST_SCREEN_PLAY,
    ST_SCREEN_END,
} st_screen_t;

typedef enum
{
    ST_NPC_STILL = 0,
    ST_NPC_FLEE,
    ST_NPC_PATROL,
    ST_NPC_CHASE,
} st_npc_state_t;

typedef enum
{
    ST_END_TAGGED = 0,
    ST_END_ESCAPED,
    ST_END_CAUGHT,
} st_end_t;

typedef struct
{
    uint8_t button;
    uint8_t event;
    uint32_t ts_ms;
} st_button_msg_t;

/* A piece's bounding box, in blocks. */
typedef struct
{
    int8_t x;
    int8_t y;
    int8_t w;
    int8_t h;
} st_box_t;

typedef struct
{
    float x;
    float y;
    float vx;
    float vy;
} st_ball_t;

typedef struct
{
    float x;
    float y;
    int16_t cur;  /* last node reached */
    int16_t next; /* node it is rolling to */
    int16_t goal; /* node the distance map leads to (patrol/chase) */
    uint8_t state;
    bool seen;
    uint32_t last_seen_ms;
    uint32_t plan_ms;
    float spot_ms;
} st_npc_t;

typedef struct
{
    uint8_t nx;
    uint8_t ny;
    uint8_t sp;
    uint8_t off;
} st_nav_t;

static const uint8_t s_bayer[4][4] = {
    {0U, 8U, 2U, 10U},
    {12U, 4U, 14U, 6U},
    {3U, 11U, 1U, 9U},
    {15U, 7U, 13U, 5U},
};

/* 5x5 balls, bit 4 = left column. */
static const uint8_t s_ball_solid[5] = {0x0EU, 0x1FU, 0x1FU, 0x1FU, 0x0EU};
static const uint8_t s_ball_ring[5] = {0x0EU, 0x11U, 0x15U, 0x11U, 0x0EU};

static const char *const s_mode_names[2] = {"FIND", "HIDE"};

static TaskHandle_t s_task = NULL;

/* Map. A set bit is a wall block. */
static uint64_t s_wall[ST_BH];
static st_box_t s_pieces[ST_MAX_PIECES];
static uint8_t s_piece_n = 0U;

/* Navigation. */
static st_nav_t s_nav = {ST_NAV_NX, ST_NAV_NY, ST_NAV_SP, ST_NAV_OFF};
static uint8_t s_node[ST_NAV_MAX];
static uint16_t s_dist[ST_NAV_MAX];
static uint16_t s_queue[ST_NAV_MAX];

/* Light falloff by squared distance. */
static uint8_t s_lvl[ST_R_MAX * ST_R_MAX + 1];
static int s_r = ST_R_FIND;
static int s_r2 = ST_R_FIND * ST_R_FIND;

/* Settings and round. */
static st_mode_t s_mode = ST_MODE_FIND;
static uint8_t s_tilt = ST_TILT_DEFAULT;
static st_ball_t s_ball;
static st_npc_t s_npc;
static uint32_t s_round_ms = 0U;
static uint32_t s_end_time_ms = 0U;
static st_end_t s_end = ST_END_TAGGED;
static int s_cam_x = 0;
static int s_cam_y = 0;

/* Tilt, in g. */
static float s_acc[2] = {0.0f, 0.0f};
static float s_neutral[2] = {0.0f, 0.0f};
static bool s_imu_ok = false;
static uint8_t s_held = 0U; /* arrow buttons held, bit = button id */

static uint32_t st_now_ms_(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

static uint32_t st_rand_(uint32_t n)
{
    return (n == 0U) ? 0U : (esp_random() % n);
}

static int st_rand_range_(int lo, int hi)
{
    return (hi <= lo) ? lo : (lo + (int)st_rand_((uint32_t)(hi - lo + 1)));
}

static void st_beep_(uint32_t hz, uint32_t ms)
{
#if defined(PIN_NUM_BUZZER)
    buzzer_tone(hz, ms);
#else
    (void)hz;
    (void)ms;
#endif
}

/* ---- Settings --------------------------------------------------------- */

static void st_load_tilt_(void)
{
    nvs_handle_t h;
    uint8_t v = 0U;
    if (nvs_open(ST_NVS_NS, NVS_READONLY, &h) != ESP_OK)
    {
        return;
    }
    if ((nvs_get_u8(h, ST_NVS_KEY, &v) == ESP_OK) && (v < 8U))
    {
        s_tilt = v;
    }
    nvs_close(h);
}

static void st_save_tilt_(void)
{
    nvs_handle_t h;
    if (nvs_open(ST_NVS_NS, NVS_READWRITE, &h) != ESP_OK)
    {
        return;
    }
    (void)nvs_set_u8(h, ST_NVS_KEY, s_tilt);
    (void)nvs_commit(h);
    nvs_close(h);
}

/* ---- Tilt ------------------------------------------------------------- */

static void st_read_imu_(void)
{
    if (!s_imu_ok)
    {
        return;
    }
    poom_imu_data_t d;
    memset(&d, 0, sizeof(d));
    if (poom_imu_stream_read_data(&d) && d.acceleration_fresh)
    {
        s_acc[0] += 0.8f * ((d.acceleration_mg[0] / 1000.0f) - s_acc[0]);
        s_acc[1] += 0.8f * ((d.acceleration_mg[1] / 1000.0f) - s_acc[1]);
    }
}

/* Turns sensor axes into screen axes (x right, y down) for tilt setting t. */
static void st_tilt_map_(uint8_t t, float ax, float ay, float *gx, float *gy)
{
    const bool swap = (t & 4U) != 0U;
    const float u = swap ? ay : ax;
    const float v = swap ? ax : ay;
    *gx = ((t & 1U) != 0U) ? -u : u;
    *gy = ((t & 2U) != 0U) ? -v : v;
}

static void st_recenter_(void)
{
    s_neutral[0] = s_acc[0];
    s_neutral[1] = s_acc[1];
}

/* ---- Map -------------------------------------------------------------- */

static inline bool st_wall_px_(int x, int y)
{
    if (((unsigned)x >= (unsigned)ST_WW) || ((unsigned)y >= (unsigned)ST_WH))
    {
        return true;
    }
    return ((s_wall[y >> ST_BLK_SHIFT] >> (x >> ST_BLK_SHIFT)) & 1ULL) != 0ULL;
}

static void st_fill_blocks_(int bx, int by, int bw, int bh, bool wall)
{
    for (int y = by; y < by + bh; ++y)
    {
        for (int x = bx; x < bx + bw; ++x)
        {
            if (((unsigned)x >= (unsigned)ST_BW) || ((unsigned)y >= (unsigned)ST_BH))
            {
                continue;
            }
            if (wall)
            {
                s_wall[y] |= (1ULL << x);
            }
            else
            {
                s_wall[y] &= ~(1ULL << x);
            }
        }
    }
}

/* A piece fits when it keeps ST_GAP blocks of floor to the border and to
 * every piece already placed, so every gap is at least 16 px wide. */
static bool st_piece_fits_(const st_box_t *b, bool edge_ok)
{
    /* Against the border is fine too, as long as there is no thin gap. */
    const int right = ST_BW - 1 - (b->x + b->w);
    const int bottom = ST_BH - 1 - (b->y + b->h);
    if (!edge_ok && ((b->x == 1) || (b->y == 1) || (right == 0) || (bottom == 0)))
    {
        return false;
    }
    if ((b->x < 1) || (b->y < 1) || (right < 0) || (bottom < 0) || ((b->x > 1) && (b->x < 1 + ST_GAP)) ||
        ((b->y > 1) && (b->y < 1 + ST_GAP)) || ((right > 0) && (right < ST_GAP)) || ((bottom > 0) && (bottom < ST_GAP)))
    {
        return false;
    }
    for (uint8_t i = 0U; i < s_piece_n; ++i)
    {
        const st_box_t *p = &s_pieces[i];
        const bool apart = (b->x >= p->x + p->w + ST_GAP) || (p->x >= b->x + b->w + ST_GAP) ||
                           (b->y >= p->y + p->h + ST_GAP) || (p->y >= b->y + b->h + ST_GAP);
        if (!apart)
        {
            return false;
        }
    }
    return true;
}

/* Finds a free spot for a w x h piece; true and fills *b when it found one.
 * edge_ok lets it stand against the border. */
static bool st_place_(int w, int h, st_box_t *b, bool edge_ok)
{
    if (s_piece_n >= ST_MAX_PIECES)
    {
        return false;
    }
    for (int tries = 0; tries < 60; ++tries)
    {
        b->w = (int8_t)w;
        b->h = (int8_t)h;
        b->x = (int8_t)st_rand_range_(1, ST_BW - 1 - w);
        b->y = (int8_t)st_rand_range_(1, ST_BH - 1 - h);
        if (st_piece_fits_(b, edge_ok))
        {
            s_pieces[s_piece_n++] = *b;
            return true;
        }
    }
    return false;
}

/* A room: a 1-block outline with two doorways on different sides. */
static void st_add_room_(void)
{
    st_box_t b;
    if (!st_place_(st_rand_range_(11, 14), st_rand_range_(9, 10), &b, false))
    {
        return;
    }
    st_fill_blocks_(b.x, b.y, b.w, 1, true);
    st_fill_blocks_(b.x, b.y + b.h - 1, b.w, 1, true);
    st_fill_blocks_(b.x, b.y, 1, b.h, true);
    st_fill_blocks_(b.x + b.w - 1, b.y, 1, b.h, true);

    const int first = (int)st_rand_(4U);
    const int second = (first + 1 + (int)st_rand_(3U)) % 4;
    const int sides[2] = {first, second};
    for (int i = 0; i < 2; ++i)
    {
        if (sides[i] < 2)
        {
            /* Top or bottom. */
            const int dx = st_rand_range_(b.x + 2, b.x + b.w - 2 - ST_DOOR);
            const int dy = (sides[i] == 0) ? b.y : (b.y + b.h - 1);
            st_fill_blocks_(dx, dy, ST_DOOR, 1, false);
        }
        else
        {
            /* Left or right. */
            const int dy = st_rand_range_(b.y + 2, b.y + b.h - 2 - ST_DOOR);
            const int dx = (sides[i] == 2) ? b.x : (b.x + b.w - 1);
            st_fill_blocks_(dx, dy, 1, ST_DOOR, false);
        }
    }
}

/* A corner: two arms, 1 block thick, meeting at one corner of the box. */
static void st_add_corner_(void)
{
    st_box_t b;
    if (!st_place_(st_rand_range_(6, 10), st_rand_range_(5, 8), &b, false))
    {
        return;
    }
    const uint32_t k = st_rand_(4U);
    const int row = ((k & 1U) != 0U) ? (b.y + b.h - 1) : b.y;
    const int col = ((k & 2U) != 0U) ? (b.x + b.w - 1) : b.x;
    st_fill_blocks_(b.x, row, b.w, 1, true);
    st_fill_blocks_(col, b.y, 1, b.h, true);
}

/* A straight wall, 1 block thick. */
static void st_add_wall_(void)
{
    st_box_t b;
    const bool across = (st_rand_(3U) != 0U);
    const bool ok = across ? st_place_(st_rand_range_(7, 13), 1, &b, true) : st_place_(1, st_rand_range_(6, 10), &b, true);
    if (ok)
    {
        st_fill_blocks_(b.x, b.y, b.w, b.h, true);
    }
}

/* A solid box, never smaller than 16x12 px. */
static void st_add_box_(void)
{
    st_box_t b;
    if (st_place_(st_rand_range_(4, 7), st_rand_range_(3, 5), &b, true))
    {
        st_fill_blocks_(b.x, b.y, b.w, b.h, true);
    }
}

static void st_gen_world_(void)
{
    /* Floor with a 1-block border. */
    const uint64_t edges = 1ULL | (1ULL << (ST_BW - 1));
    for (int r = 0; r < ST_BH; ++r)
    {
        s_wall[r] = edges;
    }
    s_wall[0] = ~0ULL;
    s_wall[ST_BH - 1] = ~0ULL;
    s_piece_n = 0U;

    if (st_rand_(10U) < 7U)
    {
        st_add_room_();
    }
    for (int i = 0; i < 2; ++i)
    {
        st_add_box_();
    }
    const int corners = st_rand_range_(1, 2);
    for (int i = 0; i < corners; ++i)
    {
        st_add_corner_();
    }
    const int walls = st_rand_range_(1, 3);
    for (int i = 0; i < walls; ++i)
    {
        st_add_wall_();
    }
    for (int i = 0; i < 8; ++i)
    {
        st_add_box_();
    }
}

static bool st_box_free_(int cx, int cy, int r)
{
    for (int y = cy - r; y <= cy + r; ++y)
    {
        for (int x = cx - r; x <= cx + r; ++x)
        {
            if (st_wall_px_(x, y))
            {
                return false;
            }
        }
    }
    return true;
}

static inline int st_node_px_x_(int i)
{
    return (int)s_nav.off + (i % (int)s_nav.nx) * (int)s_nav.sp;
}

static inline int st_node_px_y_(int i)
{
    return (int)s_nav.off + (i / (int)s_nav.nx) * (int)s_nav.sp;
}

/* ---- Navigation ------------------------------------------------------- */

static void st_build_nav_(void)
{
    const int n = (int)s_nav.nx * (int)s_nav.ny;
    memset(s_node, 0, sizeof(s_node));
    for (int i = 0; i < n; ++i)
    {
        if (st_box_free_(st_node_px_x_(i), st_node_px_y_(i), 3))
        {
            s_node[i] = ST_NAV_OK;
        }
    }
    for (int i = 0; i < n; ++i)
    {
        if ((s_node[i] & ST_NAV_OK) == 0U)
        {
            continue;
        }
        const int c = i % (int)s_nav.nx;
        const int r = i / (int)s_nav.nx;
        const int x = st_node_px_x_(i);
        const int y = st_node_px_y_(i);
        const int h = (int)s_nav.sp / 2;
        if ((c + 1 < (int)s_nav.nx) && ((s_node[i + 1] & ST_NAV_OK) != 0U) && st_box_free_(x + h, y, 3))
        {
            s_node[i] |= ST_NAV_E;
        }
        if ((r + 1 < (int)s_nav.ny) && ((s_node[i + s_nav.nx] & ST_NAV_OK) != 0U) && st_box_free_(x, y + h, 3))
        {
            s_node[i] |= ST_NAV_S;
        }
    }
}

/* Fills out[] with the neighbours of node i; returns how many. */
static int st_neighbours_(int i, int out[4])
{
    int n = 0;
    const int nx = (int)s_nav.nx;
    const int c = i % nx;
    if ((s_node[i] & ST_NAV_E) != 0U) out[n++] = i + 1;
    if ((c > 0) && ((s_node[i - 1] & ST_NAV_E) != 0U)) out[n++] = i - 1;
    if ((s_node[i] & ST_NAV_S) != 0U) out[n++] = i + nx;
    if ((i >= nx) && ((s_node[i - nx] & ST_NAV_S) != 0U)) out[n++] = i - nx;
    return n;
}

static void st_bfs_(int src)
{
    const int n = (int)s_nav.nx * (int)s_nav.ny;
    for (int i = 0; i < n; ++i)
    {
        s_dist[i] = 0xFFFFU;
    }
    if (src < 0)
    {
        return;
    }
    int head = 0;
    int tail = 0;
    s_dist[src] = 0U;
    s_queue[tail++] = (uint16_t)src;
    while (head < tail)
    {
        const int cur = s_queue[head++];
        int nb[4];
        const int k = st_neighbours_(cur, nb);
        for (int j = 0; j < k; ++j)
        {
            if (s_dist[nb[j]] == 0xFFFFU)
            {
                s_dist[nb[j]] = (uint16_t)(s_dist[cur] + 1U);
                s_queue[tail++] = (uint16_t)nb[j];
            }
        }
    }
}

/* Nearest walkable node to a pixel position, or ST_NO_NODE. */
static int st_node_at_(float px, float py)
{
    const int c0 = (int)floorf((px - (float)s_nav.off) / (float)s_nav.sp + 0.5f);
    const int r0 = (int)floorf((py - (float)s_nav.off) / (float)s_nav.sp + 0.5f);
    int best = ST_NO_NODE;
    float best_d = 1e9f;
    for (int r = r0 - 1; r <= r0 + 1; ++r)
    {
        for (int c = c0 - 1; c <= c0 + 1; ++c)
        {
            if ((c < 0) || (r < 0) || (c >= (int)s_nav.nx) || (r >= (int)s_nav.ny))
            {
                continue;
            }
            const int i = r * (int)s_nav.nx + c;
            if ((s_node[i] & ST_NAV_OK) == 0U)
            {
                continue;
            }
            const float dx = (float)st_node_px_x_(i) - px;
            const float dy = (float)st_node_px_y_(i) - py;
            const float d = dx * dx + dy * dy;
            if (d < best_d)
            {
                best_d = d;
                best = i;
            }
        }
    }
    return best;
}

static int st_random_node_(void)
{
    const int n = (int)s_nav.nx * (int)s_nav.ny;
    for (int tries = 0; tries < 200; ++tries)
    {
        const int i = (int)st_rand_((uint32_t)n);
        if ((s_node[i] & ST_NAV_OK) != 0U)
        {
            return i;
        }
    }
    for (int i = 0; i < n; ++i)
    {
        if ((s_node[i] & ST_NAV_OK) != 0U)
        {
            return i;
        }
    }
    return ST_NO_NODE;
}

/* A reachable node far from the node the last BFS started at. */
static int st_far_node_(void)
{
    const int n = (int)s_nav.nx * (int)s_nav.ny;
    uint16_t maxd = 0U;
    for (int i = 0; i < n; ++i)
    {
        if ((s_dist[i] != 0xFFFFU) && (s_dist[i] > maxd)) maxd = s_dist[i];
    }
    const uint16_t want = (uint16_t)((maxd * 3U) / 5U);
    int count = 0;
    for (int i = 0; i < n; ++i)
    {
        if ((s_dist[i] != 0xFFFFU) && (s_dist[i] >= want)) ++count;
    }
    int pick = (int)st_rand_((uint32_t)((count > 0) ? count : 1));
    for (int i = 0; i < n; ++i)
    {
        if ((s_dist[i] != 0xFFFFU) && (s_dist[i] >= want))
        {
            if (pick-- == 0) return i;
        }
    }
    return st_random_node_();
}

/* ---- Light ------------------------------------------------------------ */

static void st_set_radius_(int r)
{
    if (r > ST_R_MAX) r = ST_R_MAX;
    s_r = r;
    s_r2 = r * r;
    for (int d2 = 0; d2 <= s_r2; ++d2)
    {
        const float t = sqrtf((float)d2) / (float)r;
        float v = 18.0f * powf(1.0f - t, 1.2f);
        if (v > 16.0f) v = 16.0f;
        if (v < 0.0f) v = 0.0f;
        s_lvl[d2] = (uint8_t)v;
    }
}

/* Is (x1,y1) in sight of (x0,y0)? World pixels. */
static bool st_los_(int x0, int y0, int x1, int y1)
{
    const int dx = abs(x1 - x0);
    const int dy = -abs(y1 - y0);
    const int sx = (x0 < x1) ? 1 : -1;
    const int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    while ((x0 != x1) || (y0 != y1))
    {
        const int e2 = 2 * err;
        if (e2 >= dy)
        {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx)
        {
            err += dx;
            y0 += sy;
        }
        if (st_wall_px_(x0, y0))
        {
            return false;
        }
    }
    return true;
}

static inline int st_round_(float v)
{
    return (int)floorf(v + 0.5f);
}

/* Does the light at (x0,y0) reach the wall pixel (x1,y1)? True when the
 * first wall block the line meets is the one (x1,y1) is in. */
static bool st_los_wall_(int x0, int y0, int x1, int y1)
{
    const int dx = abs(x1 - x0);
    const int dy = -abs(y1 - y0);
    const int sx = (x0 < x1) ? 1 : -1;
    const int sy = (y0 < y1) ? 1 : -1;
    const int tbx = x1 >> ST_BLK_SHIFT;
    const int tby = y1 >> ST_BLK_SHIFT;
    int err = dx + dy;
    while ((x0 != x1) || (y0 != y1))
    {
        const int e2 = 2 * err;
        if (e2 >= dy)
        {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx)
        {
            err += dx;
            y0 += sy;
        }
        if (st_wall_px_(x0, y0))
        {
            return ((x0 >> ST_BLK_SHIFT) == tbx) && ((y0 >> ST_BLK_SHIFT) == tby);
        }
    }
    return true;
}

/* Marks in vis[] the wall blocks the light at (lx,ly) reaches: a block is
 * lit when its centre or the middle of any of its sides is in sight and
 * within the radius. Whole blocks keep long walls from flickering where the
 * line only grazes them. */
static void st_lit_blocks_(int lx, int ly, uint64_t *vis)
{
    static const int8_t pts[5][2] = {{2, 2}, {2, 0}, {2, 3}, {0, 2}, {3, 2}};
    memset(vis, 0, sizeof(uint64_t) * ST_BH);
    const int r = s_r + 4;
    int bx0 = (lx - r) >> ST_BLK_SHIFT;
    int by0 = (ly - r) >> ST_BLK_SHIFT;
    int bx1 = (lx + r) >> ST_BLK_SHIFT;
    int by1 = (ly + r) >> ST_BLK_SHIFT;
    if (bx0 < 0) bx0 = 0;
    if (by0 < 0) by0 = 0;
    if (bx1 > ST_BW - 1) bx1 = ST_BW - 1;
    if (by1 > ST_BH - 1) by1 = ST_BH - 1;
    for (int by = by0; by <= by1; ++by)
    {
        for (int bx = bx0; bx <= bx1; ++bx)
        {
            if (((s_wall[by] >> bx) & 1ULL) == 0ULL)
            {
                continue;
            }
            for (int k = 0; k < 5; ++k)
            {
                const int x = (bx << ST_BLK_SHIFT) + pts[k][0];
                const int y = (by << ST_BLK_SHIFT) + pts[k][1];
                const int dx = x - lx;
                const int dy = y - ly;
                if (((dx * dx + dy * dy) <= s_r2) && st_los_wall_(lx, ly, x, y))
                {
                    vis[by] |= (1ULL << bx);
                    break;
                }
            }
        }
    }
}

/* Can a light at (lx,ly) see the point (x,y) brightly enough? */
static bool st_lit_point_(float lx, float ly, float x, float y)
{
    const float dx = x - lx;
    const float dy = y - ly;
    const float d2 = dx * dx + dy * dy;
    const float lim = (float)(s_r - 3);
    if (d2 > lim * lim)
    {
        return false;
    }
    return st_los_(st_round_(lx), st_round_(ly), st_round_(x), st_round_(y));
}

/* ---- Drawing ---------------------------------------------------------- */

static inline void st_px_on_(uint8_t *buf, int x, int y)
{
    buf[((unsigned)y >> 3) * ARDUBOY_WIDTH + (unsigned)x] |= (uint8_t)(1U << (y & 7));
}

static inline void st_px_off_(uint8_t *buf, int x, int y)
{
    buf[((unsigned)y >> 3) * ARDUBOY_WIDTH + (unsigned)x] &= (uint8_t)~(1U << (y & 7));
}

/* Keeps the ball in the middle of the screen, except at the world's edge. */
static void st_update_cam_(void)
{
    int cx = st_round_(s_ball.x) - (ST_SW / 2);
    int cy = st_round_(s_ball.y) - (ST_SH / 2);
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;
    if (cx > ST_WW - ST_SW) cx = ST_WW - ST_SW;
    if (cy > ST_WH - ST_SH) cy = ST_WH - ST_SH;
    s_cam_x = cx;
    s_cam_y = cy;
}

static void st_draw_ball_(uint8_t *buf, float fx, float fy, const uint8_t *mask)
{
    const int wx = st_round_(fx);
    const int wy = st_round_(fy);
    const int cx = wx - s_cam_x;
    const int cy = wy - s_cam_y;
    /* Dark halo so the ball stands out on lit floor. */
    for (int dy = -3; dy <= 3; ++dy)
    {
        for (int dx = -3; dx <= 3; ++dx)
        {
            const int x = cx + dx;
            const int y = cy + dy;
            const bool corner = ((dx == -3) || (dx == 3)) && ((dy == -3) || (dy == 3));
            if (!corner && (x >= 0) && (y >= 0) && (x < ST_SW) && (y < ST_SH) && !st_wall_px_(wx + dx, wy + dy))
            {
                st_px_off_(buf, x, y);
            }
        }
    }
    for (int r = 0; r < 5; ++r)
    {
        for (int c = 0; c < 5; ++c)
        {
            const int x = cx - 2 + c;
            const int y = cy - 2 + r;
            if (((mask[r] >> (4 - c)) & 1U) && (x >= 0) && (y >= 0) && (x < ST_SW) && (y < ST_SH))
            {
                st_px_on_(buf, x, y);
            }
        }
    }
}

/* Draws the visible part of the world lit from (lxf, lyf), world pixels.
 * Every pattern is keyed to screen pixels, not world pixels: see the top. */
static void st_render_world_(uint8_t *buf, float lxf, float lyf)
{
    const int lwx = st_round_(lxf);
    const int lwy = st_round_(lyf);
    const int lx = lwx - s_cam_x;
    const int ly = lwy - s_cam_y;
    const bool hide_walls = (s_mode == ST_MODE_FIND);
    static uint64_t vis[ST_BH];
    if (hide_walls)
    {
        st_lit_blocks_(lwx, lwy, vis);
    }

    memset(buf, 0, (ARDUBOY_WIDTH * ARDUBOY_HEIGHT) / 8);

    /* Walls and the faint floor. A wall pixel next to floor is its outline
     * (with the outside corners cut, so every box looks rounded); the inside
     * is hatched, densely within the light and sparsely outside it. In FIND
     * a wall pixel only shows when the light reaches its block. */
    for (int sy = 0; sy < ST_SH; ++sy)
    {
        const int wy = sy + s_cam_y;
        for (int sx = 0; sx < ST_SW; ++sx)
        {
            const int wx = sx + s_cam_x;
            if (!st_wall_px_(wx, wy))
            {
                if (s_bayer[sy & 3][sx & 3] == 0U)
                {
                    st_px_on_(buf, sx, sy);
                }
                continue;
            }
            const int dx = sx - lx;
            const int dy = sy - ly;
            const bool near = (dx * dx + dy * dy) <= s_r2;
            if (hide_walls && (((vis[wy >> ST_BLK_SHIFT] >> (wx >> ST_BLK_SHIFT)) & 1ULL) == 0ULL))
            {
                /* A wall in the dark looks just like dark floor. */
                if (s_bayer[sy & 3][sx & 3] == 0U)
                {
                    st_px_on_(buf, sx, sy);
                }
                continue;
            }
            const bool u = st_wall_px_(wx, wy - 1);
            const bool d = st_wall_px_(wx, wy + 1);
            const bool l = st_wall_px_(wx - 1, wy);
            const bool r = st_wall_px_(wx + 1, wy);
            if (u && d && l && r)
            {
                if (near ? (((sx + sy) & 1) == 0) : (s_bayer[sy & 3][sx & 3] < 3U))
                {
                    st_px_on_(buf, sx, sy);
                }
            }
            else if (!((!u || !d) && (!l || !r)))
            {
                st_px_on_(buf, sx, sy);
            }
        }
    }

    /* The light. */
    const int y_lo = (ly - s_r < 0) ? 0 : (ly - s_r);
    const int y_hi = (ly + s_r > ST_SH - 1) ? (ST_SH - 1) : (ly + s_r);
    const int x_lo = (lx - s_r < 0) ? 0 : (lx - s_r);
    const int x_hi = (lx + s_r > ST_SW - 1) ? (ST_SW - 1) : (lx + s_r);
    for (int sy = y_lo; sy <= y_hi; ++sy)
    {
        const int dy2 = (sy - ly) * (sy - ly);
        for (int sx = x_lo; sx <= x_hi; ++sx)
        {
            const int d2 = (sx - lx) * (sx - lx) + dy2;
            if ((d2 > s_r2) || (s_lvl[d2] <= s_bayer[sy & 3][sx & 3]))
            {
                continue;
            }
            const int wx = sx + s_cam_x;
            const int wy = sy + s_cam_y;
            if (!st_wall_px_(wx, wy) && st_los_(lwx, lwy, wx, wy))
            {
                st_px_on_(buf, sx, sy);
            }
        }
    }
}

static void st_draw_hud_(uint32_t now, uint32_t fps)
{
    char line[16];

    if (s_mode == ST_MODE_FIND)
    {
        const uint32_t secs = (now - s_round_ms) / 1000U;
        (void)snprintf(line, sizeof(line), "%03lu", (unsigned long)((secs > 999U) ? 999U : secs));
        poom_arduboy_fill_rect(0, 0, 13, 7, BLACK);
        poom_arduboy_draw_tiny_text(1, 1, line, WHITE);
        if (s_npc.seen && (((now / 200U) & 1U) == 0U))
        {
            /* Exclamation mark: you can see it. */
            poom_arduboy_fill_rect(13, 0, 5, 7, BLACK);
            poom_arduboy_fill_rect(14, 1, 2, 3, WHITE);
            poom_arduboy_fill_rect(14, 5, 2, 1, WHITE);
        }
    }
    else
    {
        const uint32_t t = now - s_round_ms;
        if (t < ST_HIDE_GRACE_MS)
        {
            (void)snprintf(line, sizeof(line), "GO%lu", (unsigned long)((ST_HIDE_GRACE_MS - t + 999U) / 1000U));
        }
        else
        {
            const uint32_t played = t - ST_HIDE_GRACE_MS;
            const uint32_t left = (played >= ST_HIDE_SURVIVE_MS) ? 0U : ((ST_HIDE_SURVIVE_MS - played + 999U) / 1000U);
            (void)snprintf(line, sizeof(line), "%03lu", (unsigned long)left);
        }
        poom_arduboy_fill_rect(0, 0, 13, 7, BLACK);
        poom_arduboy_draw_tiny_text(1, 1, line, WHITE);

        /* Spotted meter: fills while the seeker's light is on you. */
        poom_arduboy_fill_rect(ST_SW - 27, 0, 27, 6, BLACK);
        poom_arduboy_draw_rect(ST_SW - 26, 0, 26, 5, WHITE);
        int fill = (int)(24.0f * s_npc.spot_ms / ST_SPOT_LIMIT_MS);
        if (fill > 24) fill = 24;
        if (fill > 0)
        {
            poom_arduboy_fill_rect(ST_SW - 25, 1, fill, 3, WHITE);
        }

        /* Where the seeker is when it is off the screen. */
        int nx = st_round_(s_npc.x) - s_cam_x;
        int ny = st_round_(s_npc.y) - s_cam_y;
        if ((nx < 0) || (ny < 0) || (nx >= ST_SW) || (ny >= ST_SH))
        {
            if (nx < 1) nx = 1;
            if (ny < 8) ny = 8;
            if (nx > ST_SW - 2) nx = ST_SW - 2;
            if (ny > ST_SH - 2) ny = ST_SH - 2;
            poom_arduboy_fill_rect((int16_t)(nx - 1), (int16_t)(ny - 1), 3, 3, (((now / 250U) & 1U) == 0U) ? WHITE : BLACK);
        }
    }

    (void)snprintf(line, sizeof(line), "%lu", (unsigned long)((fps > 99U) ? 99U : fps));
    poom_arduboy_fill_rect(ST_SW - 9, ST_SH - 7, 9, 7, BLACK);
    poom_arduboy_draw_tiny_text(ST_SW - 8, ST_SH - 6, line, WHITE);
}

static void st_draw_play_(uint32_t now, uint32_t fps)
{
    uint8_t *buf = poom_arduboy_get_buffer();
    const bool find = (s_mode == ST_MODE_FIND);
    const float lx = find ? s_ball.x : s_npc.x;
    const float ly = find ? s_ball.y : s_npc.y;

    st_update_cam_();
    st_render_world_(buf, lx, ly);

    if (!find || s_npc.seen)
    {
        st_draw_ball_(buf, s_npc.x, s_npc.y, s_ball_ring);
    }
    st_draw_ball_(buf, s_ball.x, s_ball.y, s_ball_solid);
    st_draw_hud_(now, fps);
}

static void st_draw_end_(uint32_t now, uint32_t fps)
{
    char line[22];
    st_draw_play_(now, fps);
    poom_arduboy_fill_rect(14, 16, 100, 32, BLACK);
    poom_arduboy_draw_rect(15, 17, 98, 30, WHITE);
    poom_arduboy_set_text_size(1);
    if (s_end == ST_END_TAGGED)
    {
        (void)snprintf(line, sizeof(line), "TAGGED IN %lus", (unsigned long)(s_end_time_ms / 1000U));
    }
    else if (s_end == ST_END_ESCAPED)
    {
        (void)snprintf(line, sizeof(line), "YOU ESCAPED");
    }
    else
    {
        (void)snprintf(line, sizeof(line), "CAUGHT AT %lus", (unsigned long)(s_end_time_ms / 1000U));
    }
    const int w = (int)strlen(line) * 6;
    poom_arduboy_set_cursor((int16_t)((ST_SW - w) / 2), 22);
    (void)poom_arduboy_print(line);
    poom_arduboy_set_cursor(22, 35);
    (void)poom_arduboy_print("A:AGAIN B:MENU");
}

static void st_draw_menu_(uint8_t row)
{
    char line[22];
    poom_arduboy_clear();
    poom_arduboy_set_text_size(1);
    poom_arduboy_set_cursor(2, 1);
    (void)poom_arduboy_print("SHADOW TAG");
    poom_arduboy_fill_rect(0, 0, ARDUBOY_WIDTH, 10, INVERT);

    for (uint8_t i = 0U; i < ST_MENU_ROWS; ++i)
    {
        const int16_t y = (int16_t)(16 + i * 12);
        if (i == 0U)
        {
            (void)snprintf(line, sizeof(line), "GAME %s", s_mode_names[s_mode]);
        }
        else
        {
            (void)snprintf(line, sizeof(line), "TILT %u", (unsigned)(s_tilt + 1U));
        }
        poom_arduboy_set_cursor(8, y);
        (void)poom_arduboy_print(line);
        if (i == row)
        {
            poom_arduboy_set_cursor(0, y);
            (void)poom_arduboy_print(">");
        }
    }

    /* Tilt preview: the dot rolls the way the ball will. */
    const int16_t bx = 96;
    const int16_t by = 13;
    const int16_t bs = 31;
    poom_arduboy_draw_rect(bx, by, bs, bs, WHITE);
    if (s_imu_ok)
    {
        float gx = 0.0f;
        float gy = 0.0f;
        st_tilt_map_(s_tilt, s_acc[0], s_acc[1], &gx, &gy);
        int dx = (int)(gx * 40.0f);
        int dy = (int)(gy * 40.0f);
        if (dx > 12) dx = 12;
        if (dx < -12) dx = -12;
        if (dy > 12) dy = 12;
        if (dy < -12) dy = -12;
        poom_arduboy_fill_rect((int16_t)(bx + 15 + dx - 1), (int16_t)(by + 15 + dy - 1), 3, 3, WHITE);
    }
    else
    {
        poom_arduboy_draw_tiny_text(bx + 4, by + 13, "NO", WHITE);
        poom_arduboy_draw_tiny_text(bx + 4, by + 19, "IMU", WHITE);
    }

    poom_arduboy_set_cursor(0, 47);
    (void)poom_arduboy_print("A:PLAY  B:EXIT");
    poom_arduboy_draw_tiny_text(0, 58, "TILT: DOT MUST ROLL DOWNHILL", WHITE);
    poom_arduboy_display();
}

/* ---- Round ------------------------------------------------------------ */

static bool st_ball_hits_(float fx, float fy)
{
    const int cx = st_round_(fx);
    const int cy = st_round_(fy);
    for (int r = 0; r < 5; ++r)
    {
        for (int c = 0; c < 5; ++c)
        {
            if (((s_ball_solid[r] >> (4 - c)) & 1U) && st_wall_px_(cx - 2 + c, cy - 2 + r))
            {
                return true;
            }
        }
    }
    return false;
}

/* True when every walkable node can be reached from node src. */
static bool st_all_reachable_(int src)
{
    st_bfs_(src);
    for (int i = 0; i < ST_NAV_MAX; ++i)
    {
        if (((s_node[i] & ST_NAV_OK) != 0U) && (s_dist[i] == 0xFFFFU))
        {
            return false;
        }
    }
    return true;
}

static void st_new_round_(uint32_t now)
{
    int pn = ST_NO_NODE;
    bool ok = false;
    for (int attempt = 0; (attempt < ST_GEN_TRIES) && !ok; ++attempt)
    {
        st_gen_world_();
        st_build_nav_();
        pn = st_random_node_();
        ok = (pn >= 0) && st_all_reachable_(pn);
    }
    if (!ok && (pn >= 0))
    {
        /* Never seen in testing, but never leave a node the computer could
         * be sent to but not reach. */
        (void)st_all_reachable_(pn);
        for (int i = 0; i < ST_NAV_MAX; ++i)
        {
            if (s_dist[i] == 0xFFFFU)
            {
                s_node[i] = 0U;
            }
        }
    }
    st_set_radius_((s_mode == ST_MODE_FIND) ? ST_R_FIND : ST_R_HIDE);

    memset(&s_ball, 0, sizeof(s_ball));
    s_ball.x = (float)st_node_px_x_(pn);
    s_ball.y = (float)st_node_px_y_(pn);

    st_bfs_(pn);
    const int nn = st_far_node_();
    memset(&s_npc, 0, sizeof(s_npc));
    s_npc.cur = (int16_t)nn;
    s_npc.next = ST_NO_NODE;
    s_npc.goal = ST_NO_NODE;
    s_npc.x = (float)st_node_px_x_(nn);
    s_npc.y = (float)st_node_px_y_(nn);
    s_npc.state = (s_mode == ST_MODE_FIND) ? ST_NPC_STILL : ST_NPC_PATROL;

    s_round_ms = now;
    st_update_cam_();
    st_recenter_();
}

/* Which way (-1 or +1) the ball can slip sideways to get round a corner it
 * has just hit, or 0. (ax, ay) is the blocked step, (px, py) the sideways
 * axis. A flat wall gives 0, so the ball still stops against it. */
static int st_slip_dir_(float ax, float ay, float px, float py, float vside)
{
    for (int n = 1; n <= ST_NUDGE; ++n)
    {
        const float k = (float)n;
        const bool neg = !st_ball_hits_(s_ball.x + ax - px * k, s_ball.y + ay - py * k);
        const bool pos = !st_ball_hits_(s_ball.x + ax + px * k, s_ball.y + ay + py * k);
        if (neg && !pos) return -1;
        if (pos && !neg) return 1;
        if (pos && neg) return (vside < 0.0f) ? -1 : 1;
    }
    return 0;
}

static void st_update_ball_(float dt)
{
    float gx = 0.0f;
    float gy = 0.0f;
    if (s_imu_ok)
    {
        st_tilt_map_(s_tilt, s_acc[0] - s_neutral[0], s_acc[1] - s_neutral[1], &gx, &gy);
        if (fabsf(gx) < ST_DEADZONE) gx = 0.0f;
        if (fabsf(gy) < ST_DEADZONE) gy = 0.0f;
    }
    if (s_held & (1U << BUTTON_LEFT)) gx -= ST_BUTTON_G;
    if (s_held & (1U << BUTTON_RIGHT)) gx += ST_BUTTON_G;
    if (s_held & (1U << BUTTON_UP)) gy -= ST_BUTTON_G;
    if (s_held & (1U << BUTTON_DOWN)) gy += ST_BUTTON_G;

    /* Tilting against the way the ball rolls pushes harder, so it turns
     * round quickly without making small tilts twitchy. */
    const float kx = ((gx * s_ball.vx) < 0.0f) ? ST_BRAKE : 1.0f;
    const float ky = ((gy * s_ball.vy) < 0.0f) ? ST_BRAKE : 1.0f;
    s_ball.vx += gx * ST_ACCEL * kx * dt;
    s_ball.vy += gy * ST_ACCEL * ky * dt;
    s_ball.vx -= s_ball.vx * ST_DRAG * dt;
    s_ball.vy -= s_ball.vy * ST_DRAG * dt;
    const float sp2 = s_ball.vx * s_ball.vx + s_ball.vy * s_ball.vy;
    if (sp2 > ST_VMAX * ST_VMAX)
    {
        const float k = ST_VMAX / sqrtf(sp2);
        s_ball.vx *= k;
        s_ball.vy *= k;
    }

    /* Each axis moves on its own in steps of at most half a pixel, so the
     * ball slides along a wall it is pressed against. When a step is blocked
     * only by a corner, the ball slips sideways round it. */
    const float mx = fabsf(s_ball.vx * dt);
    const float my = fabsf(s_ball.vy * dt);
    int steps = (int)ceilf(((mx > my) ? mx : my) / 0.5f);
    if (steps < 1) steps = 1;
    const float sx = s_ball.vx * dt / (float)steps;
    const float sy = s_ball.vy * dt / (float)steps;
    for (int i = 0; i < steps; ++i)
    {
        if (sx == 0.0f)
        {
            break;
        }
        if (!st_ball_hits_(s_ball.x + sx, s_ball.y))
        {
            s_ball.x += sx;
            continue;
        }
        const int dir = st_slip_dir_(sx, 0.0f, 0.0f, 1.0f, s_ball.vy);
        const float ny = s_ball.y + 0.5f * (float)dir;
        if ((dir != 0) && !st_ball_hits_(s_ball.x, ny))
        {
            s_ball.y = ny;
            continue;
        }
        s_ball.vx *= -0.2f;
        break;
    }
    for (int i = 0; i < steps; ++i)
    {
        if (sy == 0.0f)
        {
            break;
        }
        if (!st_ball_hits_(s_ball.x, s_ball.y + sy))
        {
            s_ball.y += sy;
            continue;
        }
        const int dir = st_slip_dir_(0.0f, sy, 1.0f, 0.0f, s_ball.vx);
        const float nx = s_ball.x + 0.5f * (float)dir;
        if ((dir != 0) && !st_ball_hits_(nx, s_ball.y))
        {
            s_ball.x = nx;
            continue;
        }
        s_ball.vy *= -0.2f;
        break;
    }
}

/* Moves the computer ball towards its next node; true when it got there. */
static bool st_npc_move_(float speed, float dt)
{
    if (s_npc.next < 0)
    {
        return true;
    }
    const float tx = (float)st_node_px_x_(s_npc.next);
    const float ty = (float)st_node_px_y_(s_npc.next);
    const float dx = tx - s_npc.x;
    const float dy = ty - s_npc.y;
    const float d = sqrtf(dx * dx + dy * dy);
    const float step = speed * dt;
    if (d <= step)
    {
        s_npc.x = tx;
        s_npc.y = ty;
        s_npc.cur = s_npc.next;
        s_npc.next = ST_NO_NODE;
        return true;
    }
    s_npc.x += dx / d * step;
    s_npc.y += dy / d * step;
    return false;
}

/* Next node downhill on the current distance map, or ST_NO_NODE. */
static int st_step_down_(int from)
{
    int nb[4];
    const int k = st_neighbours_(from, nb);
    int best = ST_NO_NODE;
    uint16_t best_d = s_dist[from];
    for (int j = 0; j < k; ++j)
    {
        if (s_dist[nb[j]] < best_d)
        {
            best_d = s_dist[nb[j]];
            best = nb[j];
        }
    }
    return best;
}

/* Next node away from the start of the distance map, or ST_NO_NODE. */
static int st_step_away_(int from)
{
    int nb[4];
    const int k = st_neighbours_(from, nb);
    int best = ST_NO_NODE;
    int best_d = (s_dist[from] == 0xFFFFU) ? 0 : (int)s_dist[from];
    const int off = (int)st_rand_(4U);
    for (int j = 0; j < k; ++j)
    {
        const int n = nb[(j + off) % k];
        const int d = (s_dist[n] == 0xFFFFU) ? 0 : (int)s_dist[n];
        if (d > best_d)
        {
            best_d = d;
            best = n;
        }
    }
    return best;
}

static void st_end_round_(st_end_t how, uint32_t now)
{
    s_end = how;
    s_end_time_ms = now - s_round_ms;
    if ((how == ST_END_CAUGHT) && (s_end_time_ms > ST_HIDE_GRACE_MS))
    {
        s_end_time_ms -= ST_HIDE_GRACE_MS;
    }
    if (how == ST_END_CAUGHT)
    {
        st_beep_(380U, 220U);
    }
    else
    {
        st_beep_(1800U, 70U);
        st_beep_(2600U, 90U);
    }
}

/* FIND: the computer ball hides, and runs while your light is on it. */
static bool st_update_find_(uint32_t now, float dt)
{
    const bool seen = st_lit_point_(s_ball.x, s_ball.y, s_npc.x, s_npc.y);
    if (seen)
    {
        if (!s_npc.seen && (s_npc.state == ST_NPC_STILL))
        {
            st_beep_(2400U, 20U);
        }
        s_npc.last_seen_ms = now;
        s_npc.state = ST_NPC_FLEE;
    }
    s_npc.seen = seen;

    if (s_npc.state == ST_NPC_FLEE)
    {
        if ((now - s_npc.last_seen_ms) > ST_FLEE_HOLD_MS)
        {
            s_npc.state = ST_NPC_STILL;
        }
        if ((now - s_npc.plan_ms) >= ST_REPLAN_MS)
        {
            s_npc.plan_ms = now;
            st_bfs_(st_node_at_(s_ball.x, s_ball.y));
        }
        if (st_npc_move_(ST_FLEE_SPEED, dt) && (s_npc.state == ST_NPC_FLEE))
        {
            s_npc.next = (int16_t)st_step_away_(s_npc.cur);
        }
    }
    else if (s_npc.next >= 0)
    {
        (void)st_npc_move_(ST_FLEE_SPEED, dt); /* finish the step it was on */
    }

    const float dx = s_npc.x - s_ball.x;
    const float dy = s_npc.y - s_ball.y;
    if ((dx * dx + dy * dy) < ST_TAG_D2)
    {
        st_end_round_(ST_END_TAGGED, now);
        return true;
    }
    return false;
}

/* HIDE: the computer ball carries the light and hunts you. */
static bool st_update_hide_(uint32_t now, float dt)
{
    const uint32_t t = now - s_round_ms;
    if (t < ST_HIDE_GRACE_MS)
    {
        return false;
    }
    if ((t - ST_HIDE_GRACE_MS) >= ST_HIDE_SURVIVE_MS)
    {
        st_end_round_(ST_END_ESCAPED, now);
        return true;
    }

    const bool seen = st_lit_point_(s_npc.x, s_npc.y, s_ball.x, s_ball.y);
    const float dt_ms = dt * 1000.0f;
    if (seen)
    {
        if (!s_npc.seen)
        {
            st_beep_(2400U, 20U);
        }
        s_npc.spot_ms += dt_ms;
        s_npc.last_seen_ms = now;
        s_npc.state = ST_NPC_CHASE;
        const int pn = st_node_at_(s_ball.x, s_ball.y);
        if ((pn >= 0) && ((pn != s_npc.goal) || ((now - s_npc.plan_ms) >= ST_REPLAN_MS)))
        {
            s_npc.goal = (int16_t)pn;
            s_npc.plan_ms = now;
            st_bfs_(pn);
        }
    }
    else
    {
        s_npc.spot_ms -= dt_ms * 0.5f;
        if (s_npc.spot_ms < 0.0f) s_npc.spot_ms = 0.0f;
    }
    s_npc.seen = seen;

    if (s_npc.spot_ms >= ST_SPOT_LIMIT_MS)
    {
        st_end_round_(ST_END_CAUGHT, now);
        return true;
    }

    const float speed = (s_npc.state == ST_NPC_CHASE) ? ST_CHASE_SPEED : ST_PATROL_SPEED;
    if (st_npc_move_(speed, dt))
    {
        if ((s_npc.goal < 0) || (s_npc.cur == s_npc.goal) || (s_dist[s_npc.cur] == 0xFFFFU))
        {
            /* Reached the goal (or where it last saw you): wander somewhere new. */
            s_npc.state = ST_NPC_PATROL;
            s_npc.goal = (int16_t)st_random_node_();
            st_bfs_(s_npc.goal);
        }
        s_npc.next = (int16_t)st_step_down_(s_npc.cur);
    }

    const float dx = s_npc.x - s_ball.x;
    const float dy = s_npc.y - s_ball.y;
    if ((dx * dx + dy * dy) < ST_TAG_D2)
    {
        st_end_round_(ST_END_CAUGHT, now);
        return true;
    }
    return false;
}

/* ---- App task --------------------------------------------------------- */

static void st_button_cb_(const poom_sbus_msg_t *msg, void *user_ctx)
{
    st_button_msg_t m;
    QueueHandle_t q = (QueueHandle_t)user_ctx;
    if ((msg == NULL) || (msg->len < sizeof(button_event_msg_t)) || (q == NULL))
    {
        return;
    }
    (void)memcpy(&m, msg->data, sizeof(m));
    (void)xQueueSend(q, &m, 0);
}

static void st_finish_(QueueHandle_t q)
{
    if (q != NULL)
    {
        (void)poom_sbus_unsubscribe_cb("input/button", st_button_cb_, q);
        vQueueDelete(q);
    }
    s_task = NULL;
    const uint8_t token = 1U;
    (void)poom_sbus_publish(POOM_MENU_RESUME_TOPIC, &token, sizeof(token), 0U);
    vTaskDelete(NULL);
}

static void st_task_(void *arg)
{
    (void)arg;

    QueueHandle_t q = xQueueCreate(ST_QUEUE_DEPTH, sizeof(st_button_msg_t));
    if ((q == NULL) || !poom_sbus_subscribe_cb("input/button", st_button_cb_, q))
    {
        if (q != NULL)
        {
            vQueueDelete(q);
        }
        st_finish_(NULL);
        return;
    }

#if defined(PIN_NUM_BUZZER)
    buzzer_init(PIN_NUM_BUZZER);
#endif
    st_load_tilt_();
    s_imu_ok = poom_imu_stream_try_init();
    for (int i = 0; i < 6; ++i)
    {
        st_read_imu_();
        vTaskDelay(pdMS_TO_TICKS(10U));
    }

    st_screen_t screen = ST_SCREEN_MENU;
    uint8_t row = 0U;
    uint8_t saved_tilt = s_tilt;
    bool quit = false;
    uint32_t last = st_now_ms_();
    uint32_t fps_t0 = last;
    uint32_t fps_frames = 0U;
    uint32_t fps = 0U;
    s_held = 0U;
    (void)xQueueReset(q);

    while (!quit)
    {
        const uint32_t frame_start = st_now_ms_();

        st_button_msg_t b;
        while (xQueueReceive(q, &b, 0) == pdPASS)
        {
            const bool arrow = (b.button == BUTTON_LEFT) || (b.button == BUTTON_RIGHT) || (b.button == BUTTON_UP) ||
                               (b.button == BUTTON_DOWN);
            if (arrow && (b.event == BUTTON_PRESS_DOWN))
            {
                s_held |= (uint8_t)(1U << b.button);
            }
            else if (arrow && (b.event == BUTTON_PRESS_UP))
            {
                s_held &= (uint8_t)~(1U << b.button);
            }

            if (screen == ST_SCREEN_MENU)
            {
                if (arrow && (b.event == BUTTON_PRESS_DOWN))
                {
                    const int dir = (b.button == BUTTON_RIGHT) ? 1 : -1;
                    if (b.button == BUTTON_UP)
                    {
                        row = (uint8_t)((row + ST_MENU_ROWS - 1U) % ST_MENU_ROWS);
                    }
                    else if (b.button == BUTTON_DOWN)
                    {
                        row = (uint8_t)((row + 1U) % ST_MENU_ROWS);
                    }
                    else if (row == 0U)
                    {
                        s_mode = (s_mode == ST_MODE_FIND) ? ST_MODE_HIDE : ST_MODE_FIND;
                    }
                    else
                    {
                        s_tilt = (uint8_t)((s_tilt + 8U + (uint8_t)dir) % 8U);
                    }
                }
                else if (b.event == BUTTON_SINGLE_CLICK)
                {
                    if (b.button == BUTTON_A)
                    {
                        if (s_tilt != saved_tilt)
                        {
                            st_save_tilt_();
                            saved_tilt = s_tilt;
                        }
                        st_new_round_(st_now_ms_());
                        screen = ST_SCREEN_PLAY;
                        s_held = 0U;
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
                    screen = ST_SCREEN_MENU;
                    s_held = 0U;
                }
                else if (b.button == BUTTON_A)
                {
                    if (screen == ST_SCREEN_END)
                    {
                        st_new_round_(st_now_ms_());
                        screen = ST_SCREEN_PLAY;
                        s_held = 0U;
                    }
                    else
                    {
                        st_recenter_();
                    }
                }
            }
        }
        if (quit)
        {
            break;
        }

        st_read_imu_();
        const uint32_t now = st_now_ms_();
        float dt = (float)(now - last) / 1000.0f;
        last = now;
        if (dt > 0.05f) dt = 0.05f;

        if (screen == ST_SCREEN_MENU)
        {
            st_draw_menu_(row);
        }
        else
        {
            if (screen == ST_SCREEN_PLAY)
            {
                st_update_ball_(dt);
                const bool over = (s_mode == ST_MODE_FIND) ? st_update_find_(now, dt) : st_update_hide_(now, dt);
                if (over)
                {
                    screen = ST_SCREEN_END;
                }
            }
            if (screen == ST_SCREEN_END)
            {
                st_draw_end_(now, fps);
            }
            else
            {
                st_draw_play_(now, fps);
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

        const uint32_t used = st_now_ms_() - frame_start;
        vTaskDelay(pdMS_TO_TICKS((used < ST_FRAME_MS) ? (ST_FRAME_MS - used) : 1U));
    }

    if (s_tilt != saved_tilt)
    {
        st_save_tilt_();
    }
    st_finish_(q);
}

void menu_shadow_tag_show(void)
{
    if (s_task != NULL)
    {
        return;
    }
    if (xTaskCreate(st_task_, "shadow_tag", ST_TASK_STACK, NULL, ST_TASK_PRIO, &s_task) != pdPASS)
    {
        s_task = NULL;
        const uint8_t token = 1U;
        (void)poom_sbus_publish(POOM_MENU_RESUME_TOPIC, &token, sizeof(token), 0U);
    }
}
