// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/**
 * @file menu_shadow_tag.c
 * @brief SHADOW TAG: tilt-ball hide and seek in the dark.
 *
 * The whole map fits on the screen (112x64 play area plus a 16 pixel strip on
 * the right for the time). The camera never moves, because the OLED is fed
 * over a 100 kHz I2C bus: a full frame takes about 90 ms, while a frame where
 * only the area round the light changed goes out in a fraction of that.
 *
 * Walls live on a 2 pixel block grid. The light is worked out per pixel:
 * a pixel inside the light radius is lit when the straight line from the
 * light to it meets no wall, and its brightness falls off with distance
 * through a 4x4 ordered dither, which is the nearest a 1-bit screen gets to
 * a soft glow. Pixels the walls hide stay dark, which gives the hard shadows.
 *
 * The computer ball walks a coarse grid of nodes (maze cells, or every 4
 * pixels in the arena) with a breadth-first distance map.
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

/* Geometry. */
#define ST_PLAY_W (112)
#define ST_H (64)
#define ST_MAP_H (62) /* the bottom 2 rows are wall but not drawn */
#define ST_BW (56) /* 2-pixel blocks across the play area */
#define ST_BH (32)
#define ST_HUD_X (115)

/* Maze: 11x6 cells, 8-pixel corridors, 2-pixel walls. */
#define ST_MZ_W (11)
#define ST_MZ_H (6)
#define ST_MZ_EXTRA_PCT (18U)

/* Arena: rounded blocks with at least 10 pixels between them. */
#define ST_AR_MAX_RECTS (9U)
#define ST_AR_GAP (5)

/* Navigation grid for the computer ball. */
#define ST_NAV_MAX (28 * 15)
#define ST_NAV_E (0x01U)
#define ST_NAV_S (0x02U)
#define ST_NAV_OK (0x10U)
#define ST_NO_NODE (-1)

/* Light. */
#define ST_R_MAX (30)
#define ST_R_FIND (26)
#define ST_R_HIDE (24)

/* Ball physics, in pixels and seconds. */
#define ST_ACCEL (260.0f) /* per g of tilt */
#define ST_DRAG (1.6f)
#define ST_VMAX (75.0f)
#define ST_DEADZONE (0.04f)
#define ST_BUTTON_G (0.45f) /* arrows held stand in for this much tilt */
#define ST_TAG_D2 (25.0f)

/* Computer ball. */
#define ST_FLEE_SPEED (36.0f)
#define ST_PATROL_SPEED (22.0f)
#define ST_CHASE_SPEED (38.0f)
#define ST_FLEE_HOLD_MS (2500U)
#define ST_REPLAN_MS (300U)
#define ST_HIDE_GRACE_MS (3000U)
#define ST_HIDE_SURVIVE_MS (60000U)
#define ST_SPOT_LIMIT_MS (700.0f)

#define ST_NVS_NS "shadow_tag"
#define ST_NVS_KEY "tilt"
#define ST_TILT_DEFAULT (1U)

typedef enum
{
    ST_MODE_FIND = 0,
    ST_MODE_HIDE,
} st_mode_t;

typedef enum
{
    ST_MAP_MAZE = 0,
    ST_MAP_ARENA,
} st_map_t;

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

typedef struct
{
    uint8_t bx;
    uint8_t by;
    uint8_t bw;
    uint8_t bh;
} st_rect_t;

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
static const char *const s_map_names[2] = {"MAZE", "ARENA"};

static TaskHandle_t s_task = NULL;

/* Map. A set bit is a wall block. Bits 56-63 (the HUD strip) are always set. */
static uint64_t s_wall[ST_BH];
static uint64_t s_seen[ST_BH];
static st_rect_t s_rects[ST_AR_MAX_RECTS];
static uint8_t s_rect_n = 0U;

/* Navigation. */
static st_nav_t s_nav;
static uint8_t s_node[ST_NAV_MAX];
static uint16_t s_dist[ST_NAV_MAX];
static uint16_t s_queue[ST_NAV_MAX];

/* Light falloff by squared distance. */
static uint8_t s_lvl[ST_R_MAX * ST_R_MAX + 1];
static int s_r = ST_R_FIND;
static int s_r2 = ST_R_FIND * ST_R_FIND;

/* Settings and round. */
static st_mode_t s_mode = ST_MODE_FIND;
static st_map_t s_map = ST_MAP_MAZE;
static uint8_t s_tilt = ST_TILT_DEFAULT;
static st_ball_t s_ball;
static st_npc_t s_npc;
static uint32_t s_round_ms = 0U;
static uint32_t s_end_time_ms = 0U;
static st_end_t s_end = ST_END_TAGGED;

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
        s_acc[0] += 0.5f * ((d.acceleration_mg[0] / 1000.0f) - s_acc[0]);
        s_acc[1] += 0.5f * ((d.acceleration_mg[1] / 1000.0f) - s_acc[1]);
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
    if (((unsigned)x >= (unsigned)ST_PLAY_W) || ((unsigned)y >= (unsigned)ST_H))
    {
        return true;
    }
    return ((s_wall[y >> 1] >> (x >> 1)) & 1ULL) != 0ULL;
}

static inline void st_set_block_(int bx, int by, bool wall)
{
    if (wall)
    {
        s_wall[by] |= (1ULL << bx);
    }
    else
    {
        s_wall[by] &= ~(1ULL << bx);
    }
}

static void st_clear_seen_(void)
{
    memset(s_seen, 0, sizeof(s_seen));
}

static void st_gen_maze_(void)
{
    static uint8_t visited[ST_MZ_W * ST_MZ_H];
    static uint8_t stack[ST_MZ_W * ST_MZ_H];
    static bool open_e[ST_MZ_W * ST_MZ_H];
    static bool open_s[ST_MZ_W * ST_MZ_H];

    for (int r = 0; r < ST_BH; ++r)
    {
        s_wall[r] = ~0ULL;
    }
    memset(visited, 0, sizeof(visited));
    memset(open_e, 0, sizeof(open_e));
    memset(open_s, 0, sizeof(open_s));

    /* Cell interiors. */
    for (int r = 0; r < ST_MZ_H; ++r)
    {
        for (int c = 0; c < ST_MZ_W; ++c)
        {
            for (int by = r * 5 + 1; by <= r * 5 + 4; ++by)
            {
                for (int bx = c * 5 + 1; bx <= c * 5 + 4; ++bx)
                {
                    st_set_block_(bx, by, false);
                }
            }
        }
    }

    /* Depth-first maze. */
    int sp = 0;
    int cell = (int)st_rand_(ST_MZ_W * ST_MZ_H);
    visited[cell] = 1U;
    stack[sp++] = (uint8_t)cell;
    while (sp > 0)
    {
        cell = stack[sp - 1];
        const int c = cell % ST_MZ_W;
        const int r = cell / ST_MZ_W;
        int opts[4];
        int n = 0;
        if ((c > 0) && !visited[cell - 1]) opts[n++] = 0;
        if ((c < ST_MZ_W - 1) && !visited[cell + 1]) opts[n++] = 1;
        if ((r > 0) && !visited[cell - ST_MZ_W]) opts[n++] = 2;
        if ((r < ST_MZ_H - 1) && !visited[cell + ST_MZ_W]) opts[n++] = 3;
        if (n == 0)
        {
            --sp;
            continue;
        }
        int nb = cell;
        switch (opts[st_rand_((uint32_t)n)])
        {
            case 0: nb = cell - 1; open_e[nb] = true; break;
            case 1: nb = cell + 1; open_e[cell] = true; break;
            case 2: nb = cell - ST_MZ_W; open_s[nb] = true; break;
            default: nb = cell + ST_MZ_W; open_s[cell] = true; break;
        }
        visited[nb] = 1U;
        stack[sp++] = (uint8_t)nb;
    }

    /* Knock out a few more walls so there are loops to run round. */
    for (int r = 0; r < ST_MZ_H; ++r)
    {
        for (int c = 0; c < ST_MZ_W; ++c)
        {
            const int i = r * ST_MZ_W + c;
            if ((c < ST_MZ_W - 1) && !open_e[i] && (st_rand_(100U) < ST_MZ_EXTRA_PCT)) open_e[i] = true;
            if ((r < ST_MZ_H - 1) && !open_s[i] && (st_rand_(100U) < ST_MZ_EXTRA_PCT)) open_s[i] = true;
        }
    }

    for (int r = 0; r < ST_MZ_H; ++r)
    {
        for (int c = 0; c < ST_MZ_W; ++c)
        {
            const int i = r * ST_MZ_W + c;
            if (open_e[i])
            {
                for (int by = r * 5 + 1; by <= r * 5 + 4; ++by) st_set_block_(c * 5 + 5, by, false);
            }
            if (open_s[i])
            {
                for (int bx = c * 5 + 1; bx <= c * 5 + 4; ++bx) st_set_block_(bx, r * 5 + 5, false);
            }
        }
    }

    s_nav.nx = ST_MZ_W;
    s_nav.ny = ST_MZ_H;
    s_nav.sp = 10U;
    s_nav.off = 6U;
    s_rect_n = 0U;
}

static bool st_rects_clash_(const st_rect_t *a, const st_rect_t *b)
{
    return !(((int)a->bx >= (int)b->bx + (int)b->bw + ST_AR_GAP) || ((int)b->bx >= (int)a->bx + (int)a->bw + ST_AR_GAP) ||
             ((int)a->by >= (int)b->by + (int)b->bh + ST_AR_GAP) || ((int)b->by >= (int)a->by + (int)a->bh + ST_AR_GAP));
}

static void st_gen_arena_(void)
{
    const uint64_t hud = ~((1ULL << ST_BW) - 1ULL);
    for (int r = 0; r < ST_BH; ++r)
    {
        s_wall[r] = hud | 1ULL | (1ULL << (ST_BW - 1));
    }
    s_wall[0] = ~0ULL;
    s_wall[30] = ~0ULL;
    s_wall[31] = ~0ULL;

    s_rect_n = 0U;
    for (int tries = 0; (tries < 400) && (s_rect_n < ST_AR_MAX_RECTS); ++tries)
    {
        st_rect_t r;
        r.bw = (uint8_t)(3U + st_rand_(3U));
        r.bh = (uint8_t)(3U + st_rand_(2U));
        /* Keep 10 pixels to the border too. */
        const int x_lo = 1 + ST_AR_GAP;
        const int x_hi = (ST_BW - 1 - ST_AR_GAP) - (int)r.bw;
        const int y_lo = 1 + ST_AR_GAP;
        const int y_hi = (30 - ST_AR_GAP) - (int)r.bh;
        r.bx = (uint8_t)(x_lo + (int)st_rand_((uint32_t)(x_hi - x_lo + 1)));
        r.by = (uint8_t)(y_lo + (int)st_rand_((uint32_t)(y_hi - y_lo + 1)));
        bool ok = true;
        for (uint8_t i = 0U; (i < s_rect_n) && ok; ++i)
        {
            ok = !st_rects_clash_(&r, &s_rects[i]);
        }
        if (!ok)
        {
            continue;
        }
        s_rects[s_rect_n++] = r;
        for (int by = r.by; by < r.by + r.bh; ++by)
        {
            for (int bx = r.bx; bx < r.bx + r.bw; ++bx)
            {
                st_set_block_(bx, by, true);
            }
        }
    }

    s_nav.nx = 28U;
    s_nav.ny = 15U;
    s_nav.sp = 4U;
    s_nav.off = 2U;
}

/* ---- Navigation ------------------------------------------------------- */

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

/* Is (x1,y1) in sight of (x0,y0)? A wall target counts as seen when the
 * line reaches the wall block it is in. */
static bool st_los_(int x0, int y0, int x1, int y1, bool to_wall)
{
    const int dx = abs(x1 - x0);
    const int dy = -abs(y1 - y0);
    const int sx = (x0 < x1) ? 1 : -1;
    const int sy = (y0 < y1) ? 1 : -1;
    const int tbx = x1 >> 1;
    const int tby = y1 >> 1;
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
            return to_wall && ((x0 >> 1) == tbx) && ((y0 >> 1) == tby);
        }
    }
    return true;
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
    return st_los_((int)floorf(lx + 0.5f), (int)floorf(ly + 0.5f), (int)floorf(x + 0.5f), (int)floorf(y + 0.5f), false);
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

static void st_draw_ball_(uint8_t *buf, float fx, float fy, const uint8_t *mask)
{
    const int cx = (int)floorf(fx + 0.5f);
    const int cy = (int)floorf(fy + 0.5f);
    /* Dark halo so the ball stands out on lit floor. */
    for (int y = cy - 3; y <= cy + 3; ++y)
    {
        for (int x = cx - 3; x <= cx + 3; ++x)
        {
            const bool corner = ((x == cx - 3) || (x == cx + 3)) && ((y == cy - 3) || (y == cy + 3));
            if (!corner && (x >= 0) && (y >= 0) && (x < ST_PLAY_W) && (y < ST_H) && !st_wall_px_(x, y))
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
            if (((mask[r] >> (4 - c)) & 1U) && (x >= 0) && (y >= 0) && (x < ST_PLAY_W) && (y < ST_H))
            {
                st_px_on_(buf, x, y);
            }
        }
    }
}

static void st_render_world_(uint8_t *buf, float lxf, float lyf)
{
    const bool arena = (s_map == ST_MAP_ARENA);
    const bool know_all = (s_mode == ST_MODE_HIDE);

    memset(buf, 0, (ARDUBOY_WIDTH * ARDUBOY_HEIGHT) / 8);

    /* Base layer: walls you know about, and the faint arena floor. */
    for (int y = 0; y < ST_MAP_H; ++y)
    {
        for (int x = 0; x < ST_PLAY_W; ++x)
        {
            if (st_wall_px_(x, y))
            {
                if (arena)
                {
                    st_px_on_(buf, x, y);
                }
                else if ((know_all || (((s_seen[y >> 1] >> (x >> 1)) & 1ULL) != 0ULL)) && (((x + y) & 1) == 0))
                {
                    st_px_on_(buf, x, y);
                }
            }
            else if (arena && (s_bayer[y & 3][x & 3] == 0U))
            {
                st_px_on_(buf, x, y);
            }
        }
    }

    /* Round the corners of the arena blocks and frame. */
    if (arena)
    {
        for (uint8_t i = 0U; i < s_rect_n; ++i)
        {
            const int x0 = (int)s_rects[i].bx * 2;
            const int y0 = (int)s_rects[i].by * 2;
            const int x1 = x0 + (int)s_rects[i].bw * 2 - 1;
            const int y1 = y0 + (int)s_rects[i].bh * 2 - 1;
            st_px_off_(buf, x0, y0);
            st_px_off_(buf, x1, y0);
            st_px_off_(buf, x0, y1);
            st_px_off_(buf, x1, y1);
        }
        st_px_off_(buf, 0, 0);
        st_px_off_(buf, ST_PLAY_W - 1, 0);
        st_px_off_(buf, 0, ST_MAP_H - 1);
        st_px_off_(buf, ST_PLAY_W - 1, ST_MAP_H - 1);
    }

    /* The light. */
    const int lx = (int)floorf(lxf + 0.5f);
    const int ly = (int)floorf(lyf + 0.5f);
    const int y_lo = (ly - s_r < 0) ? 0 : (ly - s_r);
    const int y_hi = (ly + s_r > ST_MAP_H - 1) ? (ST_MAP_H - 1) : (ly + s_r);
    const int x_lo = (lx - s_r < 0) ? 0 : (lx - s_r);
    const int x_hi = (lx + s_r > ST_PLAY_W - 1) ? (ST_PLAY_W - 1) : (lx + s_r);
    for (int y = y_lo; y <= y_hi; ++y)
    {
        const int dy2 = (y - ly) * (y - ly);
        for (int x = x_lo; x <= x_hi; ++x)
        {
            const int d2 = (x - lx) * (x - lx) + dy2;
            if (d2 > s_r2)
            {
                continue;
            }
            if (st_wall_px_(x, y))
            {
                if (!arena && st_los_(lx, ly, x, y, true))
                {
                    st_px_on_(buf, x, y);
                    s_seen[y >> 1] |= (1ULL << (x >> 1));
                }
                continue;
            }
            if (s_lvl[d2] <= s_bayer[y & 3][x & 3])
            {
                continue;
            }
            if (st_los_(lx, ly, x, y, false))
            {
                st_px_on_(buf, x, y);
            }
        }
    }
}

static void st_draw_hud_(uint32_t now, uint32_t fps)
{
    char line[16];
    poom_arduboy_fill_rect(ST_PLAY_W, 0, ARDUBOY_WIDTH - ST_PLAY_W, ST_H, BLACK);
    poom_arduboy_draw_tiny_text(ST_HUD_X, 1, (s_mode == ST_MODE_FIND) ? "FND" : "HID", WHITE);
    poom_arduboy_draw_tiny_text(ST_HUD_X, 8, (s_map == ST_MAP_MAZE) ? "MAZ" : "ARN", WHITE);
    poom_arduboy_draw_fast_hline(ST_HUD_X, 15, 11, WHITE);

    if (s_mode == ST_MODE_FIND)
    {
        const uint32_t secs = (now - s_round_ms) / 1000U;
        (void)snprintf(line, sizeof(line), "%03lu", (unsigned long)((secs > 999U) ? 999U : secs));
        poom_arduboy_draw_tiny_text(ST_HUD_X, 19, line, WHITE);
        if (s_npc.seen && (((now / 200U) & 1U) == 0U))
        {
            /* Exclamation mark: you can see it. */
            poom_arduboy_fill_rect(ST_HUD_X + 4, 30, 3, 8, WHITE);
            poom_arduboy_fill_rect(ST_HUD_X + 4, 40, 3, 3, WHITE);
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
        poom_arduboy_draw_tiny_text(ST_HUD_X, 19, line, WHITE);
        /* Spotted meter: fills while the seeker's light is on you. */
        poom_arduboy_draw_rect(ST_HUD_X + 3, 28, 5, 22, WHITE);
        int fill = (int)(20.0f * s_npc.spot_ms / ST_SPOT_LIMIT_MS);
        if (fill > 20) fill = 20;
        if (fill > 0)
        {
            poom_arduboy_fill_rect(ST_HUD_X + 4, 49 - fill, 3, fill, WHITE);
        }
    }

    (void)snprintf(line, sizeof(line), "%lu", (unsigned long)((fps > 99U) ? 99U : fps));
    poom_arduboy_draw_tiny_text(ST_HUD_X, 58, line, WHITE);
}

static void st_draw_play_(uint32_t now, uint32_t fps)
{
    uint8_t *buf = poom_arduboy_get_buffer();
    const bool find = (s_mode == ST_MODE_FIND);
    const float lx = find ? s_ball.x : s_npc.x;
    const float ly = find ? s_ball.y : s_npc.y;

    st_render_world_(buf, lx, ly);

    if (find)
    {
        if (s_npc.seen)
        {
            st_draw_ball_(buf, s_npc.x, s_npc.y, s_ball_ring);
        }
        st_draw_ball_(buf, s_ball.x, s_ball.y, s_ball_solid);
    }
    else
    {
        st_draw_ball_(buf, s_npc.x, s_npc.y, s_ball_ring);
        st_draw_ball_(buf, s_ball.x, s_ball.y, s_ball_solid);
    }
    st_draw_hud_(now, fps);
}

static void st_draw_end_(uint32_t now, uint32_t fps)
{
    char line[22];
    st_draw_play_(now, fps);
    poom_arduboy_fill_rect(8, 16, 96, 32, BLACK);
    poom_arduboy_draw_rect(9, 17, 94, 30, WHITE);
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
    poom_arduboy_set_cursor((int16_t)((ST_PLAY_W - w) / 2), 22);
    (void)poom_arduboy_print(line);
    poom_arduboy_set_cursor(14, 35);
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

    const char *labels[3] = {"GAME", "MAP", "TILT"};
    for (uint8_t i = 0U; i < 3U; ++i)
    {
        const int16_t y = (int16_t)(14 + i * 10);
        if (i == 0U)
        {
            (void)snprintf(line, sizeof(line), "%-5s%s", labels[i], s_mode_names[s_mode]);
        }
        else if (i == 1U)
        {
            (void)snprintf(line, sizeof(line), "%-5s%s", labels[i], s_map_names[s_map]);
        }
        else
        {
            (void)snprintf(line, sizeof(line), "%-5s%u", labels[i], (unsigned)(s_tilt + 1U));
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
    const int cx = (int)floorf(fx + 0.5f);
    const int cy = (int)floorf(fy + 0.5f);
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

static void st_new_round_(uint32_t now)
{
    if (s_map == ST_MAP_MAZE)
    {
        st_gen_maze_();
    }
    else
    {
        st_gen_arena_();
    }
    st_clear_seen_();
    st_build_nav_();
    st_set_radius_((s_mode == ST_MODE_FIND) ? ST_R_FIND : ST_R_HIDE);

    const int pn = st_random_node_();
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
    st_recenter_();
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

    s_ball.vx += gx * ST_ACCEL * dt;
    s_ball.vy += gy * ST_ACCEL * dt;
    s_ball.vx -= s_ball.vx * ST_DRAG * dt;
    s_ball.vy -= s_ball.vy * ST_DRAG * dt;
    const float sp2 = s_ball.vx * s_ball.vx + s_ball.vy * s_ball.vy;
    if (sp2 > ST_VMAX * ST_VMAX)
    {
        const float k = ST_VMAX / sqrtf(sp2);
        s_ball.vx *= k;
        s_ball.vy *= k;
    }

    const float mx = fabsf(s_ball.vx * dt);
    const float my = fabsf(s_ball.vy * dt);
    int steps = (int)ceilf(((mx > my) ? mx : my) / 0.5f);
    if (steps < 1) steps = 1;
    const float sx = s_ball.vx * dt / (float)steps;
    const float sy = s_ball.vy * dt / (float)steps;
    for (int i = 0; i < steps; ++i)
    {
        if (!st_ball_hits_(s_ball.x + sx, s_ball.y))
        {
            s_ball.x += sx;
        }
        else
        {
            s_ball.vx *= -0.25f;
            break;
        }
    }
    for (int i = 0; i < steps; ++i)
    {
        if (!st_ball_hits_(s_ball.x, s_ball.y + sy))
        {
            s_ball.y += sy;
        }
        else
        {
            s_ball.vy *= -0.25f;
            break;
        }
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
                        row = (uint8_t)((row + 2U) % 3U);
                    }
                    else if (b.button == BUTTON_DOWN)
                    {
                        row = (uint8_t)((row + 1U) % 3U);
                    }
                    else if (row == 0U)
                    {
                        s_mode = (s_mode == ST_MODE_FIND) ? ST_MODE_HIDE : ST_MODE_FIND;
                    }
                    else if (row == 1U)
                    {
                        s_map = (s_map == ST_MAP_MAZE) ? ST_MAP_ARENA : ST_MAP_MAZE;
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
