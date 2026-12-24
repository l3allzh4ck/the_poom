// SPDX-License-Identifier: MIT
/**
 * @file hp_draw.c
 * @brief HOT POTATO screens: the potato in your hands (with steam and a small
 *        wobble now and then), the throw, the catch, the blast and the
 *        "SAFE!" card, all straight into the display buffer.
 */
#include "hp_draw.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "hp_art.h"

/* The POOM's own 5x7 font (5 column bytes per character from ' '). */
extern const uint8_t poom_arduboy_font5x7[];

#define FONT_FIRST (0x20)
#define FONT_LAST  (0x7E)

static uint8_t *s_buf;

/* ---- Pixels ------------------------------------------------------------- */

static inline void put_(int x, int y, int v)
{
    if ((s_buf == NULL) || (x < 0) || (y < 0) || (x >= HP_SW) || (y >= HP_SH))
    {
        return;
    }
    uint8_t *b = &s_buf[((unsigned)y >> 3) * HP_SW + (unsigned)x];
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

static void line_(int x0, int y0, int x1, int y1, int v)
{
    int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int dy = (y1 > y0) ? (y0 - y1) : (y1 - y0);
    const int sx = (x0 < x1) ? 1 : -1;
    const int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    for (;;)
    {
        put_(x0, y0, v);
        if ((x0 == x1) && (y0 == y1))
        {
            break;
        }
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
    }
}

/* Outline of an ellipse (sampled; good enough for 1-bit rings and puffs). */
static void ellipse_(float cx, float cy, float rx, float ry, int v)
{
    if ((rx < 0.5f) || (ry < 0.5f))
    {
        put_((int)lroundf(cx), (int)lroundf(cy), v);
        return;
    }
    const int n = (int)(6.3f * ((rx > ry) ? rx : ry)) + 8;
    for (int i = 0; i < n; ++i)
    {
        const float a = 6.2831853f * (float)i / (float)n;
        put_((int)lroundf(cx + rx * cosf(a)), (int)lroundf(cy + ry * sinf(a)), v);
    }
}

static void disc_(float cx, float cy, float r, int v)
{
    const int x0 = (int)floorf(cx - r);
    const int x1 = (int)ceilf(cx + r);
    const int y0 = (int)floorf(cy - r);
    const int y1 = (int)ceilf(cy + r);
    for (int y = y0; y <= y1; ++y)
    {
        for (int x = x0; x <= x1; ++x)
        {
            const float dx = ((float)x + 0.5f) - cx;
            const float dy = ((float)y + 0.5f) - cy;
            if ((dx * dx) + (dy * dy) <= r * r)
            {
                put_(x, y, v);
            }
        }
    }
}

/* Filled star: n points between radius ro and ri, turned by rot. */
static void star_(float cx, float cy, float ro, float ri, int n, float rot, int v)
{
    float px[24];
    float py[24];
    if (n > 12)
    {
        n = 12;
    }
    const int m = n * 2;
    for (int i = 0; i < m; ++i)
    {
        const float r = (i & 1) ? ri : ro;
        const float a = rot + (3.14159265f * (float)i / (float)n);
        px[i] = cx + (r * cosf(a));
        py[i] = cy + (r * sinf(a));
    }
    const int x0 = (int)floorf(cx - ro);
    const int x1 = (int)ceilf(cx + ro);
    const int y0 = (int)floorf(cy - ro);
    const int y1 = (int)ceilf(cy + ro);
    for (int y = y0; y <= y1; ++y)
    {
        const float fy = (float)y + 0.5f;
        for (int x = x0; x <= x1; ++x)
        {
            const float fx = (float)x + 0.5f;
            bool in = false;
            for (int i = 0, j = m - 1; i < m; j = i++)
            {
                if (((py[i] > fy) != (py[j] > fy)) &&
                    (fx < ((px[j] - px[i]) * (fy - py[i]) / (py[j] - py[i])) + px[i]))
                {
                    in = !in;
                }
            }
            if (in)
            {
                put_(x, y, v);
            }
        }
    }
}

/* ---- Text --------------------------------------------------------------- */

static void glyph_(int x, int y, char ch, int v, int sc)
{
    int c = (unsigned char)ch;
    if ((c < FONT_FIRST) || (c > FONT_LAST))
    {
        c = FONT_FIRST;
    }
    const uint8_t *g = &poom_arduboy_font5x7[(c - FONT_FIRST) * 5];
    for (int col = 0; col < 5; ++col)
    {
        const uint8_t bits = g[col];
        for (int r = 0; r < 8; ++r)
        {
            if (bits & (1U << r))
            {
                fill_(x + (col * sc), y + (r * sc), sc, sc, v);
            }
        }
    }
}

static int text_w_(const char *s, int sc)
{
    const int n = (int)strlen(s);
    return (n > 0) ? ((n * 6 * sc) - sc) : 0;
}

static void text_(int x, int y, const char *s, int v, int sc)
{
    for (int i = 0; s[i] != '\0'; ++i)
    {
        glyph_(x + (i * 6 * sc), y, s[i], v, sc);
    }
}

static void ctext_(int y, const char *s, int v, int sc)
{
    text_((HP_SW - text_w_(s, sc)) / 2, y, s, v, sc);
}

static void header_(const char *s)
{
    fill_(0, 0, HP_SW, 9, 1);
    ctext_(1, s, 0, 1);
}

static void footer_(const char *s)
{
    ctext_(56, s, 1, 1);
}

/* ---- Small random numbers that repeat the same way every frame ----------- */

static uint32_t s_seed;

static void seed_(uint32_t s)
{
    s_seed = (s * 2654435761U) ^ 0x9E3779B9U;
}

static float frand_(void)
{
    s_seed = (s_seed * 1664525U) + 1013904223U;
    return (float)(s_seed >> 8) / 16777216.0f;
}

/* ---- Potato -------------------------------------------------------------- */

/* Draws sprite @p id centred on cx, cy: clears its shape, then lights it. */
static void potato_(int id, float cx, float cy)
{
    if ((id < 0) || (id >= HP_SPR_COUNT))
    {
        return;
    }
    const hp_sprite_t *s = &HP_SPRITES[id];
    const int stride = (s->w + 7) / 8;
    const int x0 = (int)lroundf(cx - ((float)s->w / 2.0f));
    const int y0 = (int)lroundf(cy - ((float)s->h / 2.0f));
    for (int y = 0; y < s->h; ++y)
    {
        for (int x = 0; x < s->w; ++x)
        {
            const int idx = (y * stride) + (x >> 3);
            const uint8_t bit = (uint8_t)(0x80U >> (x & 7));
            if (s->mask[idx] & bit)
            {
                put_(x0 + x, y0 + y, (s->bits[idx] & bit) ? 1 : 0);
            }
        }
    }
}

/* Three wavy wisps that keep rising off the potato. */
static void steam_(int cx, int top, uint32_t now)
{
    const uint32_t tick = now / 70U;
    const float sway = (float)now / 260.0f;
    for (int k = 0; k < 3; ++k)
    {
        const int ox = (k - 1) * 9;
        const int rise = (int)((tick + (uint32_t)(k * 3)) % 9U);
        for (int i = 0; i < 6; ++i)
        {
            const int yy = top - rise - i;
            if ((yy <= 10) || ((i == 5) && (rise > 4)) || ((i == 4) && (rise > 7)))
            {
                continue; /* stays under the title bar and thins out at the top */
            }
            const int xx = cx + ox + (int)lroundf(1.4f * sinf((((float)yy + (float)k) / 1.6f) + sway));
            put_(xx, yy, 1);
        }
    }
}

/* The resting potato wobbles now and then, like a ball that just caught
 * something: still, then a quick left-right-left rock, then still again. */
static void resting_potato_(int cx, int cy, uint32_t now)
{
    const uint32_t c = now % 2400U;
    int id = HP_SPR_REST;
    int dx = 0;
    if ((c >= 1300U) && (c < 1420U))
    {
        id = HP_SPR_TILT_L;
        dx = -1;
    }
    else if ((c >= 1420U) && (c < 1540U))
    {
        id = HP_SPR_TILT_R;
        dx = 1;
    }
    else if ((c >= 1540U) && (c < 1660U))
    {
        id = HP_SPR_TILT_L;
        dx = -1;
    }
    potato_(id, (float)(cx + dx), (float)cy);
}

static void holding_(const char *head, uint32_t now)
{
    header_(head);
    resting_potato_(64, 36, now);
    steam_(64, 22, now);
    footer_("A = THROW");
}

/* Not holding it: a dotted arrow to the other POOM if you just threw it. */
static void waiting_(bool passed, uint32_t now)
{
    header_(passed ? "PASSED!" : "SAFE...");
    if (passed)
    {
        const int phase = (int)((now / 140U) % 4U);
        for (int i = 0; i < 40; i += 3)
        {
            if (((i / 3) + phase) % 4 != 0)
            {
                put_(44 + i, 32, 1);
            }
        }
        line_(84, 29, 87, 32, 1);
        line_(87, 32, 84, 35, 1);
    }
    ctext_(40, "phew...", 1, 1);
    footer_(passed ? "THEY'VE GOT IT" : "FOR NOW");
}

/* ---- Throw and catch ----------------------------------------------------- */

static void arc_(float t, float x0, float y0, float x1, float y1, float peak, float *x, float *y)
{
    *x = x0 + ((x1 - x0) * t);
    *y = y0 + ((y1 - y0) * t) - (peak * 4.0f * t * (1.0f - t));
}

/* Dotted trail behind the potato along the same arc. */
static void trail_(float t, float x0, float y0, float x1, float y1, float peak)
{
    const int upto = (int)(t * 60.0f) - 7;
    for (int i = 0; i < upto; i += 2)
    {
        float x;
        float y;
        arc_((float)i / 60.0f, x0, y0, x1, y1, peak, &x, &y);
        put_((int)lroundf(x), (int)lroundf(y), 1);
    }
}

static const float k_out_t[HP_ARC_FRAMES] = {0.10f, 0.22f, 0.36f, 0.50f, 0.64f, 0.78f, 0.92f, 1.08f};
static const float k_in_t[HP_ARC_FRAMES] = {0.00f, 0.14f, 0.28f, 0.42f, 0.56f, 0.70f, 0.85f, 1.00f};

/* Sender's screen; @p fa is the time since the A press. */
static void throw_(uint32_t fa, uint32_t now)
{
    if (fa < HP_WIND_MS)
    {
        header_("YOU'VE GOT IT!");
        potato_(HP_SPR_WIND, 64.0f, 37.0f);
        footer_("A = THROW");
        return;
    }
    if (fa < HP_LIFT_MS)
    {
        header_("YOU'VE GOT IT!");
        potato_(HP_SPR_LIFT, 64.0f, 31.0f);
        return;
    }
    const uint32_t i = (fa - HP_LIFT_MS) / HP_ARC_STEP_MS;
    if (i >= HP_ARC_FRAMES)
    {
        waiting_(true, now);
        return;
    }
    float x;
    float y;
    const float t = k_out_t[i];
    trail_(t, 64.0f, 34.0f, 156.0f, 34.0f, 13.0f);
    arc_(t, 64.0f, 34.0f, 156.0f, 34.0f, 13.0f, &x, &y);
    potato_(HP_SPR_SPIN0 + (int)i, x, y);
    header_("WHOOSH!");
}

/* Catcher's screen while the potato is on its way. */
static void incoming_(uint32_t fa, bool passed_before, uint32_t now)
{
    if (fa < HP_INCOMING_MS)
    {
        waiting_(passed_before, now);
        return;
    }
    uint32_t i = (fa - HP_INCOMING_MS) / HP_ARC_STEP_MS;
    if (i >= HP_ARC_FRAMES)
    {
        i = HP_ARC_FRAMES - 1U;
    }
    float x;
    float y;
    const float t = k_in_t[i];
    trail_(t, -28.0f, 34.0f, 64.0f, 36.0f, 13.0f);
    arc_(t, -28.0f, 34.0f, 64.0f, 36.0f, 13.0f, &x, &y);
    potato_(HP_SPR_SPIN0 + (int)i, x, y);
    header_("INCOMING!");
}

/* Just caught: squash on landing, bounce, then back to holding it. */
static void caught_(uint32_t fa, uint32_t now)
{
    if (fa < HP_LAND_END_MS)
    {
        header_("CAUGHT IT!");
        potato_(HP_SPR_LAND, 64.0f, 38.0f);
        line_(44, 44, 40, 47, 1);
        line_(84, 44, 88, 47, 1);
        line_(46, 38, 41, 37, 1);
        line_(82, 38, 87, 37, 1);
        return;
    }
    if (fa < HP_BOUNCE_END_MS)
    {
        header_("CAUGHT IT!");
        potato_(HP_SPR_BOUNCE, 64.0f, 33.0f);
        return;
    }
    holding_((fa < HP_CAUGHT_MSG_MS) ? "CAUGHT IT!" : "YOU'VE GOT IT!", now);
}

/* ---- Blast --------------------------------------------------------------- */

#define CHUNKS (14)

static void uhoh_(uint32_t ba, uint8_t round, uint32_t now)
{
    /* 4 frames of 90 ms then 4 of 60 ms, faster and faster */
    int p = (ba < 360U) ? (int)(ba / 90U) : (4 + (int)((ba - 360U) / 60U));
    if (p > 7)
    {
        p = 7;
    }
    seed_(((uint32_t)round << 4) + (uint32_t)p);
    static const int jx_opts[4] = {-2, -1, 1, 2};
    const int jx = jx_opts[(int)(frand_() * 4.0f) & 3];
    const int jy = (int)(frand_() * 3.0f) - 1;
    header_("UH OH...");
    const bool glow = (p >= 4) && (p & 1);
    potato_((glow ? HP_SPR_GLOW0 : HP_SPR_SWELL0) + p, (float)(64 + jx), (float)(36 + jy));
    steam_(64, 22 - (p / 2), now * 2U);
}

static void burst_(uint32_t ba)
{
    static const float radius[4] = {8.0f, 15.0f, 23.0f, 31.0f};
    int i = (int)((ba - HP_FLASH_END_MS) / 60U);
    if (i > 3)
    {
        i = 3;
    }
    const float r = radius[i];
    star_(64.0f, 34.0f, r, r * 0.55f, 9, (float)i * 0.3f, 1);
    if (r > 12.0f)
    {
        star_(64.0f, 34.0f, r * 0.6f, r * 0.33f, 7, -(float)i * 0.4f, 0);
    }
    if (r > 20.0f)
    {
        disc_(64.0f, 34.0f, r * 0.25f, 1);
    }
}

static void debris_(uint32_t ba, uint8_t round)
{
    const float cx = 64.0f;
    const float cy = 34.0f;
    int step = (int)((ba - HP_BURST_END_MS) / HP_DEBRIS_STEP_MS);
    if (step >= (int)HP_DEBRIS_FRAMES)
    {
        step = (int)HP_DEBRIS_FRAMES - 1;
    }
    /* shock rings */
    if (step < 3)
    {
        const float r = 36.0f + ((float)step * 8.0f);
        ellipse_(cx, cy, r, r * 0.6f, 1);
        if (step < 2)
        {
            ellipse_(cx, cy, r - 4.0f, (r * 0.6f) - 3.0f, 1);
        }
    }
    /* smoke puffs: grow, rise and break up */
    static const int puffs[4][3] = {{-18, 2, 3}, {17, 0, 4}, {-4, -6, 4}, {6, 8, 2}};
    if (step < 7)
    {
        for (int k = 0; k < 4; ++k)
        {
            const float rr = (float)(puffs[k][2] + step);
            const float px = cx + (float)puffs[k][0];
            const float py = cy + (float)puffs[k][1] - (float)(step * 2);
            ellipse_(px, py, rr, rr, 1);
            if (step >= 4)
            {
                for (int yy = (int)(py - rr); yy <= (int)(py + rr); yy += 2)
                {
                    for (int xx = (int)(px - rr); xx <= (int)(px + rr); ++xx)
                    {
                        put_(xx, yy, 0);
                    }
                }
            }
        }
    }
    /* potato chunks flying out and falling */
    seed_(0xB00Fu + round);
    for (int k = 0; k < CHUNKS; ++k)
    {
        const float a = (6.2831853f * (float)k / (float)CHUNKS) + ((frand_() - 0.5f) * 0.4f);
        const float v = 4.5f + (frand_() * 2.0f);
        static const int sizes[6] = {2, 3, 3, 4, 4, 5};
        const int sz = sizes[(int)(frand_() * 6.0f) % 6];
        float x = cx;
        float y = cy;
        const float vx = v * cosf(a);
        float vy = (v * sinf(a) * 0.8f) - 1.2f;
        for (int s = 0; s <= step; ++s)
        {
            x += vx;
            y += vy;
            vy += 0.55f;
        }
        const int ix = (int)lroundf(x);
        const int iy = (int)lroundf(y);
        fill_(ix, iy, sz, sz, 1);
        if (sz >= 3)
        {
            put_(ix + sz - 1, iy, 0); /* nicked corner, so it reads as a chunk */
            put_(ix + 1, iy + 1, 0);
        }
    }
}

static void boom_card_(uint32_t ba)
{
    const int k = (int)(((ba - HP_BOOM_CARD_MS) / 300U) % 2U);
    ctext_(10 + k, "BOOM!", 1, 3);
    ctext_(38, "YOU LOSE", 1, 1);
    static const int crumbs[6][2] = {{20, 51}, {31, 52}, {96, 51}, {108, 52}, {60, 52}, {72, 51}};
    const int anim = (int)((ba / 300U) % 2U);
    for (int j = 0; j < 6; ++j)
    {
        const int x = crumbs[j][0];
        const int y = crumbs[j][1];
        fill_(x, y, 2, 2, 1);
        for (int i = 0; i < 3; ++i)
        {
            const int yy = y - 2 - i - ((anim + j) % 2);
            put_(x + (((i + anim + j) % 2) ? 1 : 0), yy, 1);
        }
    }
    if (ba >= HP_AGAIN_MS)
    {
        footer_("A = AGAIN");
    }
}

static void win_card_(uint32_t ba)
{
    const uint32_t wa = ba - HP_UHOH_MS;
    const int k = (int)((wa / 220U) % 2U);
    header_("THE POTATO BLEW!");
    ctext_(17 - k, "SAFE!", 1, 3);
    ctext_(45, "YOU WIN", 1, 1);
    static const int stars[4][2] = {{14, 20}, {110, 18}, {22, 44}, {104, 46}};
    for (int i = 0; i < 4; ++i)
    {
        const int x = stars[i][0];
        const int y = stars[i][1];
        if (((k + i) % 2) == 0)
        {
            line_(x - 2, y, x + 2, y, 1);
            line_(x, y - 2, x, y + 2, 1);
        }
        else
        {
            put_(x, y, 1);
        }
    }
    if (ba >= HP_AGAIN_MS)
    {
        footer_("A = AGAIN");
    }
}

static void blast_(uint32_t ba, uint8_t round, uint32_t now)
{
    if (ba < HP_UHOH_MS)
    {
        uhoh_(ba, round, now);
    }
    else if (ba < HP_FLASH_END_MS)
    {
        fill_(0, 0, HP_SW, HP_SH, 1);
    }
    else if (ba < HP_BURST_END_MS)
    {
        burst_(ba);
    }
    else if (ba < HP_BOOM_CARD_MS)
    {
        debris_(ba, round);
    }
    else
    {
        boom_card_(ba);
    }
}

/* ---- Screens ------------------------------------------------------------- */

void hp_draw_begin(uint8_t *buf)
{
    s_buf = buf;
    if (s_buf != NULL)
    {
        memset(s_buf, 0, (HP_SW * HP_SH) / 8);
    }
}

static void ready_(const hp_t *g, uint8_t me, uint32_t now)
{
    const uint32_t a = now - g->phase_t0;
    header_("HOT POTATO");
    const int n = 3 - (int)(a / (HP_READY_MS / 3U));
    char num[2] = {(char)('0' + ((n < 1) ? 1 : n)), '\0'};
    ctext_(19, num, 1, 3);
    ctext_(50, (g->holder == me) ? "YOU START WITH IT" : "THEY START WITH IT", 1, 1);
}

void hp_draw_game(const hp_t *g, uint8_t me, uint32_t now)
{
    switch ((hp_phase_t)g->phase)
    {
    case HP_PH_READY:
        ready_(g, me, now);
        break;

    case HP_PH_PLAY:
    {
        const uint32_t fa = now - g->flight_t0;
        const bool got_it = (g->holder == me);
        if (g->flying)
        {
            if (got_it)
            {
                incoming_(fa, g->passes >= 2U, now);
            }
            else
            {
                throw_(fa, now);
            }
        }
        else if (got_it)
        {
            if (g->thrower == HP_NOBODY)
            {
                holding_(((now - g->phase_t0) < 600U) ? "GO!" : "YOU'VE GOT IT!", now);
            }
            else
            {
                caught_(fa, now);
            }
        }
        else
        {
            if (g->thrower == me)
            {
                throw_(fa, now); /* finishes the arc, then "PASSED!" */
            }
            else
            {
                waiting_(false, now);
            }
        }
        break;
    }

    case HP_PH_BOOM:
    default:
    {
        const uint32_t ba = now - g->phase_t0;
        if (g->loser == me)
        {
            blast_(ba, g->round, now);
        }
        else if (ba < HP_UHOH_MS)
        {
            waiting_(g->thrower == me, now);
        }
        else
        {
            win_card_(ba);
        }
        break;
    }
    }
}

void hp_draw_title(uint32_t now)
{
    header_("HOT POTATO");
    resting_potato_(64, 34, now);
    steam_(64, 20, now);
    footer_("A = PLAY  B = QUIT");
}

void hp_draw_message(uint32_t now, const char *head, const char *l1, const char *l2)
{
    (void)now;
    header_((head != NULL) ? head : "HOT POTATO");
    if (l1 != NULL)
    {
        ctext_(24, l1, 1, 1);
    }
    if (l2 != NULL)
    {
        ctext_(36, l2, 1, 1);
    }
}
