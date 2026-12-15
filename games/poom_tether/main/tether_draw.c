// SPDX-License-Identifier: MIT
/**
 * @file tether_draw.c
 * @brief TETHER drawing: the jungle layers, rings, rope, climbers, hazards
 *        and screens, all straight into the display buffer.
 */

#include "tether_draw.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "Arduboy2.h"
#include "tether_art.h"

#define Z (TG_ZOOM)

static uint8_t *s_buf;

static inline void put_(int x, int y, int v)
{
    if ((x < 0) || (y < 0) || (x >= TG_SW) || (y >= TG_SH))
    {
        return;
    }
    uint8_t *b = &s_buf[((unsigned)y >> 3) * TG_SW + (unsigned)x];
    const uint8_t bit = (uint8_t)(1U << (y & 7));
    if (v)
    {
        *b |= bit;
    }
    else
    {
        *b &= (uint8_t)~bit;
    }
}

static void fill_(int x, int y, int w, int h, int v)
{
    for (int j = 0; j < h; ++j)
    {
        for (int i = 0; i < w; ++i)
        {
            put_(x + i, y + j, v);
        }
    }
}

static void box_(int x, int y, int w, int h)
{
    fill_(x, y, w, h, 0);
    for (int i = 0; i < w; ++i)
    {
        put_(x + i, y, 1);
        put_(x + i, y + h - 1, 1);
    }
    for (int j = 0; j < h; ++j)
    {
        put_(x, y + j, 1);
        put_(x + w - 1, y + j, 1);
    }
}

static void text_(int x, int y, const char *s)
{
    poom_arduboy_draw_tiny_text((int16_t)x, (int16_t)y, s, 1U);
}

static int text_w_(const char *s)
{
    return poom_arduboy_tiny_text_width(s);
}

/* Text with a black outline so it reads over the jungle. */
static void text_out_(int x, int y, const char *s)
{
    fill_(x - 1, y - 1, text_w_(s) + 2, 7, 0);
    text_(x, y, s);
}

static void text_c_(int cx, int y, const char *s)
{
    text_(cx - (text_w_(s) / 2), y, s);
}

/* Draws a sprite with its top-left (before the halo) at x, y. */
static void spr_(const ta_sprite_t *s, int x, int y)
{
    const int x0 = x + s->ox;
    const int y0 = y + s->oy;
    for (int r = 0; r < s->h; ++r)
    {
        const int py = y0 + r;
        if ((py < 0) || (py >= TG_SH))
        {
            continue;
        }
        const uint32_t m = s->mask[r];
        const uint32_t l = s->lit[r];
        for (int c = 0; c < s->w; ++c)
        {
            const uint32_t bit = 1UL << (s->w - 1 - c);
            if (m & bit)
            {
                put_(x0 + c, py, (l & bit) ? 1 : 0);
            }
        }
    }
}

static inline int wrap_(int v, int n)
{
    v %= n;
    return (v < 0) ? (v + n) : v;
}

/* ---- Jungle layers ------------------------------------------------------ */

static void jungle_(float cam_px, bool canopy)
{
    const int off_far = (int)floorf(cam_px * 0.25f);
    const int off_near = (int)floorf(cam_px * 0.55f);
    const int off_can = (int)floorf(cam_px);

    for (int p = 0; p < 8; ++p)
    {
        uint8_t *row = &s_buf[p * TG_SW];
        const uint8_t *fl = ta_far_lit[p];
        const uint8_t *nl = ta_near_lit[p];
        const uint8_t *nm = ta_near_mask[p];
        int sf = wrap_(off_far, TA_FAR_L);
        int sn = wrap_(off_near, TA_NEAR_L);
        for (int x = 0; x < TG_SW; ++x)
        {
            row[x] = (uint8_t)(((fl[sf]) & (uint8_t)~nm[sn]) | nl[sn]);
            if (++sf == TA_FAR_L) sf = 0;
            if (++sn == TA_NEAR_L) sn = 0;
        }
    }
    if (!canopy)
    {
        return;
    }
    for (int p = 0; p < TA_CAN_PAGES; ++p)
    {
        uint8_t *row = &s_buf[p * TG_SW];
        const uint8_t *cl = ta_can_lit[p];
        const uint8_t *cm = ta_can_mask[p];
        int sc = wrap_(off_can, TA_CAN_L);
        for (int x = 0; x < TG_SW; ++x)
        {
            row[x] = (uint8_t)((row[x] & (uint8_t)~cm[sc]) | cl[sc]);
            if (++sc == TA_CAN_L) sc = 0;
        }
    }
}

/* ---- Pieces --------------------------------------------------------------- */

static inline int sx_(const tg_t *g, float wx)
{
    return (int)floorf(((wx - g->camx) * Z) + 0.5f);
}

static inline int sy_(const tg_t *g, float wy)
{
    return (int)floorf(((wy - g->camy) * Z) + 0.5f);
}

static void vine_(int x, int y_end, int wiggle_off)
{
    for (int y = 2; y < y_end; ++y)
    {
        const int xx = x + (int)lroundf(sinf((float)(y + wiggle_off) * 0.35f) * 0.7f);
        put_(xx - 1, y, 0);
        put_(xx + 1, y, 0);
        put_(xx, y, 1);
    }
}

static void star_(int x, int y)
{
    for (int d = -2; d <= 2; ++d)
    {
        for (int e = -1; e <= 1; ++e)
        {
            put_(x + d, y + e, 0);
            put_(x + e, y + d, 0);
        }
    }
    for (int d = -2; d <= 2; ++d)
    {
        put_(x + d, y, 1);
        put_(x, y + d, 1);
    }
}

/* Braided rope with a sag in the middle. */
static void rope_(int x0, int y0, int x1, int y1, float sag)
{
    const float dx = (float)(x1 - x0);
    const float dy = (float)(y1 - y0);
    const int n = (int)sqrtf((dx * dx) + (dy * dy)) + 1;
    for (int k = 0; k <= n; ++k)
    {
        const float t = (float)k / (float)n;
        const int x = (int)lroundf((float)x0 + (dx * t));
        const int y = (int)lroundf((float)y0 + (dy * t) + (sag * 4.0f * t * (1.0f - t)));
        put_(x, y - 1, 0);
        put_(x, y + 2, 0);
        const int ph = k & 3;
        put_(x, y + ((ph < 2) ? 0 : 1), 1);
        put_(x, y + ((ph < 2) ? 1 : 0), ((ph == 1) || (ph == 3)) ? 1 : 0);
    }
}

static void brackets_(int cx, int cy)
{
    static const int8_t c[4][4] = {{-7, -6, 1, 1}, {7, -6, -1, 1}, {-7, 6, 1, -1}, {7, 6, -1, -1}};
    for (int i = 0; i < 4; ++i)
    {
        for (int k = 0; k < 3; ++k)
        {
            put_(cx + c[i][0] + (c[i][2] * k), cy + c[i][1], 1);
            put_(cx + c[i][0], cy + c[i][1] + (c[i][3] * k), 1);
        }
    }
}

static void stamina_bar_(int x, int y, float v, const ta_sprite_t *icon)
{
    spr_(icon, x, y);
    box_(x + 6, y, 18, 5);
    int n = (int)(16.0f * v + 0.5f);
    n = (n < 0) ? 0 : ((n > 16) ? 16 : n);
    fill_(x + 7, y + 1, n, 3, 1);
}

/* State of a climber for drawing. */
typedef struct
{
    int cx;      /* middle on screen */
    int cy;
    int top;     /* top of the sprite */
    int wx;      /* waist, where the rope is tied */
    int wy;
    bool fall;
    bool hold;
} pose_t;

static pose_t pose_(const tg_t *g, int i, uint32_t now)
{
    const tg_climber_t *c = &g->c[i];
    pose_t p;
    p.cx = sx_(g, c->x);
    p.cy = sy_(g, c->y);
    p.hold = (c->bar != TG_NO_BAR) && (g->phase != TG_PHASE_FALL) && (g->phase != TG_PHASE_END);
    p.fall = !p.hold && (((int32_t)(now - c->stun_until) < 0) || (g->phase == TG_PHASE_FALL) || (g->phase == TG_PHASE_END));
    if (p.hold)
    {
        /* Hands on the bottom of the ring. */
        const tg_bar_t *b = &g->bars[c->bar];
        p.cx = sx_(g, b->x);
        p.top = sy_(g, b->y) + 1;
        p.wx = p.cx - 3;
        p.wy = p.top + 13;
    }
    else if (p.fall)
    {
        p.top = p.cy - 10;
        p.wx = p.cx - 3;
        p.wy = p.top + 6;
    }
    else
    {
        p.top = sy_(g, c->y - TG_HANG) + 1;
        p.wx = p.cx - 3;
        p.wy = p.top + 13;
    }
    return p;
}

static void climber_(const pose_t *p, int i)
{
    const ta_sprite_t *s;
    if (i == 0)
    {
        s = p->hold ? &TA_A_HANG : (p->fall ? &TA_A_FALL : &TA_A_SWING);
    }
    else
    {
        s = p->hold ? &TA_B_HANG : (p->fall ? &TA_B_FALL : &TA_B_REACH);
    }
    spr_(s, p->cx - 8, p->top);
}

/* ---- Game view ------------------------------------------------------------- */

void td_play(const tg_t *g, uint32_t now, const td_opts_t *o)
{
    s_buf = poom_arduboy_get_buffer();
    const float cam_px = g->camx * Z;
    const int wig = (int)lroundf(g->camy * Z);
    jungle_(cam_px, true);

    /* Vines and rings. */
    int rx[TG_BAR_MAX];
    int ry[TG_BAR_MAX];
    for (int i = 0; i < (int)g->bar_n; ++i)
    {
        rx[i] = sx_(g, g->bars[i].x);
        ry[i] = sy_(g, g->bars[i].y);
        if ((rx[i] > -8) && (rx[i] < (TG_SW + 8)))
        {
            vine_(rx[i], ry[i] - 3, wig);
        }
    }

    /* Warnings: a parrot arrow at the right edge, a coconut shaking in the
     * canopy with a sign under it. */
    for (uint32_t i = 0U; i < TG_BIRD_MAX; ++i)
    {
        const tg_bird_t *b = &g->birds[i];
        if ((b->st == 1U) && ((((now - b->t0) / 150U) & 1U) == 0U))
        {
            int y = sy_(g, b->y) - 2;
            y = (y < 14) ? 14 : ((y > 57) ? 57 : y);
            spr_(&TA_ARROW_L, 123, y);
        }
    }
    for (uint32_t i = 0U; i < TG_ROCK_MAX; ++i)
    {
        const tg_rock_t *r = &g->rocks[i];
        if (r->st == 1U)
        {
            const int x = sx_(g, r->x);
            const int shake = ((now / 60U) & 1U) ? 1 : -1;
            spr_(&TA_COCO, x - 4 + shake, 3);
            if ((((now - r->t0) / 180U) & 1U) == 0U)
            {
                box_(x - 4, 14, 9, 9);
                for (int k = 0; k < 4; ++k) put_(x, 16 + k, 1);
                put_(x, 21, 1);
            }
        }
    }

    for (int i = 0; i < (int)g->bar_n; ++i)
    {
        if ((rx[i] > -8) && (rx[i] < (TG_SW + 8)))
        {
            spr_(&TA_LOOP, rx[i] - 4, ry[i] - 4);
        }
    }

    /* Parrots and falling coconuts fly behind the climbers. */
    for (uint32_t i = 0U; i < TG_BIRD_MAX; ++i)
    {
        const tg_bird_t *b = &g->birds[i];
        if (b->st == 2U)
        {
            const float by = b->y + (2.0f * sinf(b->phase * 0.35f));
            const ta_sprite_t *s = (((int)b->phase) & 1) ? &TA_PARROT2 : &TA_PARROT1;
            spr_(s, sx_(g, b->x) - 8, sy_(g, by) - 4);
        }
    }
    for (uint32_t i = 0U; i < TG_ROCK_MAX; ++i)
    {
        const tg_rock_t *r = &g->rocks[i];
        if (r->st == 2U)
        {
            spr_(&TA_COCO, sx_(g, r->x) - 4, sy_(g, r->y) - 4);
        }
    }

    /* Rope, then the climbers. */
    pose_t p[2] = {pose_(g, 0, now), pose_(g, 1, now)};
    {
        const float dx = (float)(p[1].wx - p[0].wx);
        const float dy = (float)(p[1].wy - p[0].wy);
        const float d = sqrtf((dx * dx) + (dy * dy));
        const float slack = (TG_ROPE * Z) - d;
        float sag = (slack > 0.0f) ? (0.45f * slack) : 0.0f;
        sag = (sag > 10.0f) ? 10.0f : sag;
        rope_(p[0].wx, p[0].wy, p[1].wx, p[1].wy, sag);
    }
    for (int i = 0; i < 2; ++i)
    {
        climber_(&p[i], i);
    }
    /* Held rings go back over the hands. */
    for (int i = 0; i < 2; ++i)
    {
        if (p[i].hold)
        {
            const int b = g->c[i].bar;
            spr_(&TA_LOOP_NH, rx[b] - 4, ry[b] - 4);
        }
    }

    /* Marks round the ring a swinging climber is about to grab. */
    if (g->phase == TG_PHASE_RUN)
    {
        for (int i = 0; i < 2; ++i)
        {
            const tg_climber_t *c = &g->c[i];
            if ((c->bar == TG_NO_BAR) && (g->c[1 - i].bar != TG_NO_BAR) && ((int32_t)(now - c->stun_until) >= 0))
            {
                const int b = tg_reach(g, i, 13.0f);
                if (b != TG_NO_BAR)
                {
                    brackets_(rx[b], ry[b]);
                }
            }
        }
    }

    /* Leaf bursts where something hit, and stars over a stunned climber. */
    for (uint32_t i = 0U; i < TG_POOF_MAX; ++i)
    {
        const tg_poof_t *f = &g->poofs[i];
        if (!f->on)
        {
            continue;
        }
        const float a = (float)(now - f->t0);
        const int x = sx_(g, f->x);
        const int y = sy_(g, f->y);
        static const int8_t dir[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        const float dist = 3.0f + (a * 0.03f);
        for (int k = 0; k < 4; ++k)
        {
            const int lx = x + (int)((float)dir[k][0] * dist);
            const int ly = y + (int)((float)dir[k][1] * dist * 0.7f) + (int)(a * a * 0.00004f);
            spr_((k & 1) ? &TA_LEAF_B : &TA_LEAF_A, lx - 1, ly - 1);
        }
        if (a < 140.0f)
        {
            star_(x, y);
        }
    }
    for (int i = 0; i < 2; ++i)
    {
        if (((int32_t)(now - g->c[i].stun_until) < 0) && (g->phase == TG_PHASE_RUN))
        {
            const int sx = p[i].cx - 3 + ((((now / 110U) + (uint32_t)i) & 1U) ? -5 : 4);
            star_(sx, p[i].top - 2);
        }
    }

    /* With two POOMs, a chevron under your own climber shows which one is
     * yours. */
    if (o->two && (o->me >= 0) && (o->me < 2) && (g->phase != TG_PHASE_END))
    {
        const pose_t *m = &p[o->me];
        int x = m->cx - 5;
        int y = m->top + 22;
        if (y > 58)
        {
            /* No room under you at the bottom of a swing: sit beside your
             * feet, on the side away from the rope. */
            y = 58;
            x += (p[1 - o->me].cx < m->cx) ? 10 : -10;
        }
        spr_(&TA_CHEVRON, x, y);
    }

    /* Distance plaque and, on HARD, the grip bars. */
    char buf[24];
    snprintf(buf, sizeof(buf), "%luM", (unsigned long)g->meters);
    const int pw = text_w_(buf) + 4;
    box_(0, 0, pw, 9);
    text_(2, 2, buf);
    if (g->level == 1U)
    {
        box_(pw + 1, 0, 26, 13);
        stamina_bar_(pw + 2, 1, g->c[0].stamina, &TA_HAT);
        stamina_bar_(pw + 2, 7, g->c[1].stamina, &TA_BAND);
    }

    /* Hints in the empty space at the bottom. */
    if (g->phase == TG_PHASE_READY)
    {
        if (o->two)
        {
            text_c_(64, 57, "BOTH HOLD A");
        }
        else
        {
            text_c_(64, 57, "HOLD LEFT AND A");
        }
    }
    if ((g->phase == TG_PHASE_READY) || ((g->phase == TG_PHASE_RUN) && ((now - g->phase_ms) < 2500U)))
    {
        for (int i = 0; i < 2; ++i)
        {
            const char *label;
            if (o->two)
            {
                label = NULL; /* the chevron marks your climber */
            }
            else
            {
                label = (i == 0) ? "LEFT" : "A";
            }
            if (label != NULL)
            {
                const int y = p[i].top + 22;
                if (y < 52)
                {
                    text_out_(p[i].cx - 3 - (text_w_(label) / 2), y, label);
                }
            }
        }
    }
    if (o->fps > 0U)
    {
        snprintf(buf, sizeof(buf), "%lu", (unsigned long)o->fps);
        text_(TG_SW - text_w_(buf) - 1, 59, buf);
    }
}

void td_end_box(const tg_t *g, uint32_t now, const td_opts_t *o)
{
    (void)o;
    s_buf = poom_arduboy_get_buffer();
    char buf[24];
    box_(22, 18, 84, 31);
    snprintf(buf, sizeof(buf), "FELL AT %luM", (unsigned long)g->meters);
    text_c_(64, 21, buf);
    if (g->new_best)
    {
        if (((now / 250U) & 1U) == 0U)
        {
            text_c_(64, 29, "NEW BEST");
        }
    }
    else
    {
        snprintf(buf, sizeof(buf), "BEST %luM", (unsigned long)g->best);
        text_c_(64, 29, buf);
    }
    if ((now - g->end_ms) >= TG_END_GUARD_MS)
    {
        text_c_(64, 40, "A AGAIN   B MENU");
    }
}

/* ---- Title ------------------------------------------------------------------ */

static void logo_(int x, int y)
{
    for (int j = 0; j < TA_LOGO_H; ++j)
    {
        for (int i = 0; i < TA_LOGO_W; ++i)
        {
            const uint8_t bit = (uint8_t)(0x80U >> (i & 7));
            if (ta_logo_mask[j][i >> 3] & bit)
            {
                put_(x + i, y + j, (ta_logo_lit[j][i >> 3] & bit) ? 1 : 0);
            }
        }
    }
}

void td_title(uint32_t now, int row, uint8_t level, uint32_t best)
{
    s_buf = poom_arduboy_get_buffer();
    const float cam_px = (float)now * 0.012f; /* a slow drift */
    jungle_(cam_px, true);

    /* Black band for the logo, the two climbers hanging bottom left. */
    fill_(5, 9, 77, 22, 0);
    logo_(10, 13);

    vine_(14, 33, 0);
    vine_(36, 34, 0);
    spr_(&TA_LOOP, 10, 34);
    spr_(&TA_LOOP, 32, 35);
    rope_(11, 52, 33, 53, 6.0f);
    spr_(&TA_A_HANG, 6, 39);
    spr_(&TA_B_HANG, 28, 40);
    spr_(&TA_LOOP_NH, 10, 34);
    spr_(&TA_LOOP_NH, 32, 35);

    char buf[24];
    if (best > 0U)
    {
        snprintf(buf, sizeof(buf), "BEST %luM", (unsigned long)best);
        text_out_(88, 13, buf);
    }

    box_(56, 33, 72, 31);
    static const char *const rows[2] = {"SOLO", "2 POOMS"};
    for (int i = 0; i < 2; ++i)
    {
        text_(68, 36 + (i * 8), rows[i]);
    }
    text_(68, 52, (level == 0U) ? "LEVEL NORMAL" : "LEVEL HARD");
    spr_(&TA_ARROW_R, 61, 36 + (row * 8));
}

void td_message(uint32_t now, const char *l1, const char *l2, const char *l3)
{
    s_buf = poom_arduboy_get_buffer();
    jungle_((float)now * 0.012f, true);
    box_(6, 16, 116, 34);
    if (l1 != NULL) text_c_(64, 20, l1);
    if (l2 != NULL) text_c_(64, 30, l2);
    if (l3 != NULL) text_c_(64, 40, l3);
}
