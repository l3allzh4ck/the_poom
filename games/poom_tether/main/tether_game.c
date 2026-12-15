// SPDX-License-Identifier: MIT
/**
 * @file tether_game.c
 * @brief TETHER rules: two climbers on one rope, swinging right.
 *
 * Each climber holds a ring while its button is held. Let go and it drops;
 * once the rope pulls tight it swings round its partner like a pendulum, and
 * holding the button again grabs any ring the hands pass. The rope only pulls,
 * never pushes. If both let go together there is nothing to hang from and the
 * run ends.
 *
 * Rings are placed so that every next ring sits on the arc the back climber
 * swings through after letting go from rest. A press in mid air away from a
 * ring is a small kick that adds speed to the swing.
 *
 * Parrots fly in from the right after a warning arrow. They only ever fly
 * below the climbers that hang on rings, through the space the swinging
 * climber passes, and a climber holding a ring cannot be hit by one.
 * Coconuts shake in the canopy before they drop. Either knocks the climber it
 * hits off its ring and stuns it for a moment.
 */

#include "tether_game.h"

#include <math.h>
#include <string.h>

static inline float clampf_(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static uint32_t rand_(uint32_t n)
{
    return (n == 0U) ? 0U : (tg_rand_u32() % n);
}

static float frand_(void)
{
    return (float)(tg_rand_u32() & 0xFFFFU) / 65535.0f;
}

static void sfx_(tg_t *g, uint8_t id)
{
    g->sfx[g->sfx_head % TG_SFX_MAX] = id;
    g->sfx_head++;
}

uint32_t tg_metres(const tg_t *g)
{
    const float m = (g->progress - TG_START_X) / TG_PX_PER_M;
    return (m > 0.0f) ? (uint32_t)m : 0U;
}

/* ---- Rings ------------------------------------------------------------ */

/* Highest point a climber reaches on the far side of its partner after
 * letting go from rest at (rx, ry), partner's middle at (px, py). */
static float apex_y_(float rx, float ry, float px, float py)
{
    const float l = TG_ROPE;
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
    return ys - (h * (s2 + (TG_SNAP_KEEP * (1.0f - s2))));
}

static void gen_next_(tg_t *g)
{
    if ((g->bar_n < 2U) || (g->bar_n >= TG_BAR_MAX))
    {
        return;
    }
    const tg_bar_t *r = &g->bars[g->bar_n - 2U];
    const tg_bar_t *f = &g->bars[g->bar_n - 1U];
    const float px = f->x;
    const float py = f->y + TG_HANG;
    const float apex = apex_y_(r->x, r->y + TG_HANG, px, py);

    const float rn = TG_ROPE - 0.5f - (2.5f * frand_());
    const float lim = sqrtf((rn * rn) - (TG_BAR_STEP_MIN * TG_BAR_STEP_MIN));

    float lo = apex - (TG_GRAB_R - 2.5f);
    float hi = TG_BAR_YMAX + TG_HANG;
    lo = fmaxf(lo, TG_BAR_YMIN + TG_HANG);
    lo = fmaxf(lo, py - lim);
    lo = fmaxf(lo, py - TG_BAR_RISE);
    hi = fminf(hi, py + lim);
    hi = fminf(hi, py + TG_BAR_RISE);

    float ny;
    if (lo <= hi)
    {
        const float t = frand_();
        ny = lo + ((hi - lo) * t * t);
    }
    else
    {
        ny = hi;
    }
    const float dy = ny - py;
    const float step = sqrtf(fmaxf((rn * rn) - (dy * dy), TG_BAR_STEP_MIN * TG_BAR_STEP_MIN));

    g->bars[g->bar_n].x = px + step;
    g->bars[g->bar_n].y = ny - TG_HANG;
    ++g->bar_n;
}

static void update_bars_(tg_t *g)
{
    while ((g->bar_n > 3U) && (g->bars[0].x < (g->camx - 20.0f)) && (g->c[0].bar != 0) && (g->c[1].bar != 0))
    {
        (void)memmove(&g->bars[0], &g->bars[1], (size_t)(g->bar_n - 1U) * sizeof(g->bars[0]));
        --g->bar_n;
        for (int i = 0; i < 2; ++i)
        {
            if (g->c[i].bar > 0)
            {
                --g->c[i].bar;
            }
        }
    }
    while ((g->bar_n < TG_BAR_MAX) && (g->bars[g->bar_n - 1U].x < (g->camx + TG_VIEW_W + 48.0f)))
    {
        gen_next_(g);
    }
}

/* ---- Climbers --------------------------------------------------------- */

static void hold_(tg_t *g, tg_climber_t *c, int bar)
{
    c->bar = (int16_t)bar;
    c->x = g->bars[bar].x;
    c->y = g->bars[bar].y + TG_HANG;
    c->vx = 0.0f;
    c->vy = 0.0f;
    c->om = 0.0f;
    c->taut = false;
}

static void let_go_(tg_climber_t *c)
{
    c->bar = TG_NO_BAR;
    c->vx = 0.0f;
    c->vy = 0.0f;
    c->om = 0.0f;
    c->taut = false;
}

static int reach_(const tg_t *g, const tg_climber_t *c, const tg_climber_t *p, float radius)
{
    const float hx = c->x;
    const float hy = c->y - TG_HANG;
    int best = TG_NO_BAR;
    float best_d2 = radius * radius;
    for (int i = 0; i < (int)g->bar_n; ++i)
    {
        if (i == p->bar)
        {
            continue;
        }
        const float dx = g->bars[i].x - hx;
        const float dy = g->bars[i].y - hy;
        const float d2 = (dx * dx) + (dy * dy);
        if (d2 > best_d2)
        {
            continue;
        }
        if (p->bar != TG_NO_BAR)
        {
            const float rx = g->bars[i].x - p->x;
            const float ry = (g->bars[i].y + TG_HANG) - p->y;
            if (((rx * rx) + (ry * ry)) > ((TG_ROPE + 1.0f) * (TG_ROPE + 1.0f)))
            {
                continue;
            }
        }
        best = i;
        best_d2 = d2;
    }
    return best;
}

int tg_reach(const tg_t *g, int who, float radius)
{
    return reach_(g, &g->c[who], &g->c[1 - who], radius);
}

static bool can_grab_(const tg_t *g, const tg_climber_t *c, uint32_t now)
{
    if ((c->bar != TG_NO_BAR) || !c->want || ((int32_t)(now - c->stun_until) < 0))
    {
        return false;
    }
    return !((g->level == 1U) && c->tired);
}

static void swing_(tg_climber_t *c, const tg_climber_t *p, float dt)
{
    const float l = TG_ROPE;
    if (c->taut)
    {
        c->om += -(TG_G / l) * sinf(c->th) * dt;
        const float wmax = TG_VMAX / l;
        c->om = clampf_(c->om, -wmax, wmax);
        c->th += c->om * dt;
        const float s = sinf(c->th);
        const float k = cosf(c->th);
        c->x = p->x + (l * s);
        c->y = p->y + (l * k);
        c->vx = l * c->om * k;
        c->vy = -l * c->om * s;
        if (((l * c->om * c->om) + (TG_G * k)) < 0.0f)
        {
            c->taut = false;
        }
        return;
    }

    c->vy += TG_G * dt;
    c->x += c->vx * dt;
    c->y += c->vy * dt;
    const float dx = c->x - p->x;
    const float dy = c->y - p->y;
    const float d2 = (dx * dx) + (dy * dy);
    if (d2 < (l * l))
    {
        return;
    }

    const float d = sqrtf(d2);
    const float th = atan2f(dx, dy);
    const float tx = cosf(th);
    const float ty = -sinf(th);
    const float vt = (c->vx * tx) + (c->vy * ty);
    const float vr = ((c->vx * dx) + (c->vy * dy)) / d;
    float e = vt * vt;
    if (vr > 0.0f)
    {
        e += TG_SNAP_KEEP * vr * vr;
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

static void fall_pair_(tg_t *g, float dt)
{
    for (int i = 0; i < 2; ++i)
    {
        g->c[i].vy += TG_G * dt;
        g->c[i].x += g->c[i].vx * dt;
        g->c[i].y += g->c[i].vy * dt;
        g->c[i].taut = false;
    }
    const float dx = g->c[1].x - g->c[0].x;
    const float dy = g->c[1].y - g->c[0].y;
    const float d = sqrtf((dx * dx) + (dy * dy));
    if (d > TG_ROPE)
    {
        const float nx = dx / d;
        const float ny = dy / d;
        const float half = 0.5f * (d - TG_ROPE);
        g->c[0].x += nx * half;
        g->c[0].y += ny * half;
        g->c[1].x -= nx * half;
        g->c[1].y -= ny * half;
        const float rel = ((g->c[1].vx - g->c[0].vx) * nx) + ((g->c[1].vy - g->c[0].vy) * ny);
        if (rel > 0.0f)
        {
            g->c[0].vx += nx * 0.5f * rel;
            g->c[0].vy += ny * 0.5f * rel;
            g->c[1].vx -= nx * 0.5f * rel;
            g->c[1].vy -= ny * 0.5f * rel;
        }
    }
}

static void knock_(tg_t *g, tg_climber_t *c, float kvx, float kvy, uint32_t now)
{
    if (c->bar != TG_NO_BAR)
    {
        let_go_(c);
    }
    c->taut = false;
    c->vx += kvx;
    c->vy += kvy;
    c->stun_until = now + TG_STUN_MS;
    sfx_(g, TG_SFX_HIT);
}

/* ---- Hazards ---------------------------------------------------------- */

static void poof_(tg_t *g, float x, float y, uint32_t now)
{
    for (uint32_t i = 0U; i < TG_POOF_MAX; ++i)
    {
        if (!g->poofs[i].on)
        {
            g->poofs[i].on = true;
            g->poofs[i].x = x;
            g->poofs[i].y = y;
            g->poofs[i].t0 = now;
            return;
        }
    }
}

/* Height band a parrot may fly in: below the bodies of climbers that hang on
 * the rings around the pair, and above the bottom of the swing, so it only
 * ever crosses the path of the swinging climber. Returns false if there is
 * no room right now. */
static bool bird_band_(const tg_t *g, float *ymin, float *ymax)
{
    int lo = TG_BAR_MAX;
    int hi = -1;
    for (int i = 0; i < 2; ++i)
    {
        if (g->c[i].bar != TG_NO_BAR)
        {
            lo = (g->c[i].bar < lo) ? g->c[i].bar : lo;
            hi = (g->c[i].bar > hi) ? g->c[i].bar : hi;
        }
    }
    if (hi < 0)
    {
        return false;
    }
    hi += 1; /* and the next ring, which the swinging climber is heading for */
    if (hi >= (int)g->bar_n)
    {
        hi = (int)g->bar_n - 1;
    }
    float top = 1e9f;
    float low = -1e9f;
    for (int i = lo; i <= hi; ++i)
    {
        top = fminf(top, g->bars[i].y);
        low = fmaxf(low, g->bars[i].y);
    }
    /* Body bottom 7 below the middle, parrot half height 3.5, bob 2, gap 2. */
    *ymin = low + TG_HANG + 7.0f + 3.5f + 2.0f + 2.0f;
    *ymax = top + TG_HANG + TG_ROPE + 4.0f;
    return *ymin <= *ymax;
}

static void spawn_(tg_t *g, uint32_t now)
{
    const uint32_t m = tg_metres(g);

    if ((m >= TG_BIRD_FROM_M) && ((int32_t)(now - g->next_bird_ms) >= 0))
    {
        float ymin = 0.0f;
        float ymax = 0.0f;
        if (!bird_band_(g, &ymin, &ymax))
        {
            g->next_bird_ms = now + 300U; /* try again soon */
        }
        else
        {
            for (uint32_t i = 0U; i < TG_BIRD_MAX; ++i)
            {
                tg_bird_t *b = &g->birds[i];
                if (b->st == 0U)
                {
                    const float extra = fminf((float)m / 25.0f, 14.0f);
                    b->st = 1U;
                    b->t0 = now;
                    b->y = ymin + ((ymax - ymin) * frand_());
                    b->vx = -(16.0f + (float)rand_(12U) + extra);
                    b->phase = frand_() * 6.28f;
                    break;
                }
            }
            const uint32_t base = (m > 340U) ? 1800U : (5200U - (m * 10U));
            g->next_bird_ms = now + base + rand_(1600U);
        }
    }

    if ((m >= TG_ROCK_FROM_M) && ((int32_t)(now - g->next_rock_ms) >= 0))
    {
        const float front = fmaxf(g->c[0].x, g->c[1].x);
        int cand[TG_BAR_MAX];
        int nc = 0;
        for (int b = 0; b < (int)g->bar_n; ++b)
        {
            const float sx = g->bars[b].x - g->camx;
            if ((g->bars[b].x > (front + 4.0f)) && (sx > 34.0f) && (sx < (TG_VIEW_W - 8.0f)))
            {
                cand[nc++] = b;
            }
        }
        if (nc > 0)
        {
            for (uint32_t i = 0U; i < TG_ROCK_MAX; ++i)
            {
                if (g->rocks[i].st == 0U)
                {
                    const int b = cand[rand_((uint32_t)nc)];
                    g->rocks[i].st = 1U;
                    g->rocks[i].x = g->bars[b].x - 5.0f + (float)rand_(11U);
                    g->rocks[i].y = 0.0f;
                    g->rocks[i].vy = 0.0f;
                    g->rocks[i].t0 = now;
                    break;
                }
            }
        }
        const uint32_t base = (m > 375U) ? 2500U : (7000U - (m * 12U));
        g->next_rock_ms = now + base + rand_(2000U);
    }
}

/* Hit test against a climber's body. */
static bool hits_(const tg_climber_t *c, float x, float y, float rx, float ry)
{
    const float dx = (c->x - x) / rx;
    const float dy = ((c->y + 1.0f) - y) / ry;
    return ((dx * dx) + (dy * dy)) < 1.0f;
}

static void update_hazards_(tg_t *g, uint32_t now, float dt)
{
    const bool live = (g->phase == TG_PHASE_RUN);

    for (uint32_t i = 0U; i < TG_BIRD_MAX; ++i)
    {
        tg_bird_t *b = &g->birds[i];
        if (b->st == 1U)
        {
            if ((now - b->t0) >= TG_BIRD_WARN_MS)
            {
                b->st = 2U;
                b->x = g->camx + TG_VIEW_W + 8.0f;
            }
            continue;
        }
        if (b->st != 2U)
        {
            continue;
        }
        b->x += b->vx * dt;
        b->phase += 9.0f * dt;
        if (b->x < (g->camx - 14.0f))
        {
            b->st = 0U;
            continue;
        }
        const float by = b->y + (2.0f * sinf(b->phase * 0.35f));
        for (int k = 0; live && (k < 2); ++k)
        {
            tg_climber_t *c = &g->c[k];
            /* Parrots never hit a climber holding a ring. */
            if ((c->bar == TG_NO_BAR) && ((int32_t)(now - c->stun_until) >= 0) && hits_(c, b->x, by, 7.0f, 8.0f))
            {
                knock_(g, c, -50.0f, -20.0f, now);
                poof_(g, b->x, by, now);
                b->st = 0U;
                break;
            }
        }
    }

    for (uint32_t i = 0U; i < TG_ROCK_MAX; ++i)
    {
        tg_rock_t *r = &g->rocks[i];
        if (r->st == 1U)
        {
            if ((now - r->t0) >= TG_ROCK_WARN_MS)
            {
                r->st = 2U;
                r->y = g->camy + (10.0f / TG_ZOOM);
                r->vy = 0.0f;
            }
            continue;
        }
        if (r->st != 2U)
        {
            continue;
        }
        r->vy += (TG_G * 0.6f) * dt;
        r->y += r->vy * dt;
        if (r->y > (g->camy + TG_VIEW_H + 10.0f))
        {
            r->st = 0U;
            continue;
        }
        for (int k = 0; live && (k < 2); ++k)
        {
            if (((int32_t)(now - g->c[k].stun_until) >= 0) && hits_(&g->c[k], r->x, r->y, 6.0f, 8.0f))
            {
                knock_(g, &g->c[k], 0.0f, 60.0f, now);
                poof_(g, r->x, r->y, now);
                r->st = 0U;
                break;
            }
        }
    }

    for (uint32_t i = 0U; i < TG_POOF_MAX; ++i)
    {
        if (g->poofs[i].on && ((now - g->poofs[i].t0) >= TG_POOF_MS))
        {
            g->poofs[i].on = false;
        }
    }
}

/* ---- Camera ------------------------------------------------------------ */

static float cam_y_target_(const tg_t *g, bool *ok)
{
    int lo = TG_BAR_MAX;
    int hi = -1;
    float held_low = -1e9f;
    for (int i = 0; i < 2; ++i)
    {
        const int b = g->c[i].bar;
        if (b != TG_NO_BAR)
        {
            lo = (b < lo) ? b : lo;
            hi = (b > hi) ? b : hi;
            held_low = fmaxf(held_low, g->bars[b].y);
        }
    }
    if (hi < 0)
    {
        *ok = false;
        return g->camy;
    }
    *ok = true;
    hi += 2;
    if (hi >= (int)g->bar_n)
    {
        hi = (int)g->bar_n - 1;
    }
    float top = 1e9f;
    for (int i = lo; i <= hi; ++i)
    {
        top = fminf(top, g->bars[i].y);
    }
    /* The highest ring near the pair sits just under the canopy; if the
     * swing below the lowest held ring would leave the screen, lift the
     * view, but never so far that the top ring goes into the canopy. */
    const float want_top = top - (15.0f / TG_ZOOM);
    const float want_low = (held_low + TG_HANG + TG_ROPE + 4.0f) - (64.0f / TG_ZOOM);
    return fminf(top - (9.0f / TG_ZOOM), fmaxf(want_top, want_low));
}

static void update_camera_(tg_t *g, float dt, bool snap)
{
    const float rear = fminf(g->c[0].x, g->c[1].x);
    const float target = rear - TG_CAM_REAR;
    if (snap)
    {
        g->camx = target;
    }
    else if (target > g->camx)
    {
        g->camx += (target - g->camx) * fminf(1.0f, 5.0f * dt);
    }
    if ((rear - g->camx) < 6.0f)
    {
        g->camx = rear - 6.0f;
    }

    bool ok = false;
    const float ty = cam_y_target_(g, &ok);
    if (ok)
    {
        g->camy = snap ? ty : (g->camy + ((ty - g->camy) * fminf(1.0f, 3.0f * dt)));
    }
}

/* ---- Round ------------------------------------------------------------ */

void tg_new_round(tg_t *g, uint32_t now)
{
    const uint8_t level = g->level;
    const uint32_t best = g->best;
    const uint8_t sfx_head = g->sfx_head;
    uint8_t sfx[TG_SFX_MAX];
    (void)memcpy(sfx, g->sfx, sizeof(sfx));
    (void)memset(g, 0, sizeof(*g));
    g->level = level;
    g->best = best;
    g->sfx_head = sfx_head;
    (void)memcpy(g->sfx, sfx, sizeof(sfx));

    g->bars[0].x = TG_START_X;
    g->bars[0].y = TG_START_Y;
    g->bars[1].x = TG_START_X + TG_START_GAP;
    g->bars[1].y = TG_START_Y;
    g->bar_n = 2U;
    for (int i = 0; i < 2; ++i)
    {
        hold_(g, &g->c[i], i);
        g->c[i].stamina = 1.0f;
    }
    g->progress = TG_START_X;
    update_camera_(g, 0.0f, true);
    update_bars_(g);
    g->phase = TG_PHASE_READY;
    g->phase_ms = now;
    g->next_bird_ms = now;
    g->next_rock_ms = now + 2000U;
}

bool tg_step(tg_t *g, uint32_t now, float dt, const bool want[2], const uint16_t taps[2])
{
    g->c[0].want = want[0];
    g->c[1].want = want[1];

    if (g->phase == TG_PHASE_END)
    {
        update_hazards_(g, now, dt);
        return false;
    }

    if (g->phase == TG_PHASE_READY)
    {
        if (want[0] && want[1])
        {
            g->phase = TG_PHASE_RUN;
            g->phase_ms = now;
            g->next_bird_ms = now + 3000U;
            g->next_rock_ms = now + 5000U;
            sfx_(g, TG_SFX_START);
        }
        update_hazards_(g, now, dt);
        return false;
    }

    if (g->phase == TG_PHASE_FALL)
    {
        const int steps = (int)ceilf(dt / TG_STEP_S);
        const float h = dt / (float)((steps > 0) ? steps : 1);
        for (int s = 0; s < steps; ++s)
        {
            fall_pair_(g, h);
        }
        update_hazards_(g, now, dt);
        const float floor_y = g->camy + TG_VIEW_H + 14.0f;
        if (((now - g->phase_ms) >= TG_FALL_MS) || ((g->c[0].y > floor_y) && (g->c[1].y > floor_y)))
        {
            g->phase = TG_PHASE_END;
            g->end_ms = now;
            g->meters = tg_metres(g);
            if (g->meters > g->best)
            {
                g->best = g->meters;
                g->new_best = true;
            }
            return true;
        }
        return false;
    }

    if (g->level == 1U)
    {
        for (int i = 0; i < 2; ++i)
        {
            tg_climber_t *c = &g->c[i];
            if (c->bar != TG_NO_BAR)
            {
                c->stamina -= TG_STAM_DRAIN * dt;
                if (c->stamina <= 0.0f)
                {
                    c->stamina = 0.0f;
                    c->tired = true;
                    let_go_(c);
                    sfx_(g, TG_SFX_TIRED);
                }
            }
            else
            {
                c->stamina += TG_STAM_FILL * dt;
                if (c->stamina > 1.0f) c->stamina = 1.0f;
                if (c->stamina >= TG_STAM_REGRAB) c->tired = false;
            }
        }
    }

    bool grabbed[2] = {false, false};
    const int steps = (int)ceilf(dt / TG_STEP_S);
    const float h = dt / (float)((steps > 0) ? steps : 1);
    for (int s = 0; s < steps; ++s)
    {
        for (int i = 0; i < 2; ++i)
        {
            tg_climber_t *c = &g->c[i];
            if (can_grab_(g, c, now))
            {
                const int b = reach_(g, c, &g->c[1 - i], TG_GRAB_R);
                if (b != TG_NO_BAR)
                {
                    hold_(g, c, b);
                    grabbed[i] = true;
                    sfx_(g, TG_SFX_GRAB);
                }
            }
        }
        for (int i = 0; i < 2; ++i)
        {
            if ((g->c[i].bar != TG_NO_BAR) && !g->c[i].want)
            {
                let_go_(&g->c[i]);
                g->swung = true;
            }
        }

        if ((g->c[0].bar == TG_NO_BAR) && (g->c[1].bar == TG_NO_BAR))
        {
            if (!g->both_free)
            {
                g->both_free = true;
                g->both_free_ms = now;
            }
            fall_pair_(g, h);
        }
        else
        {
            g->both_free = false;
            for (int i = 0; i < 2; ++i)
            {
                if (g->c[i].bar == TG_NO_BAR)
                {
                    swing_(&g->c[i], &g->c[1 - i], h);
                }
            }
        }
    }

    for (int i = 0; i < 2; ++i)
    {
        tg_climber_t *c = &g->c[i];
        const tg_climber_t *p = &g->c[1 - i];
        if ((taps[i] == 0U) || grabbed[i] || (c->bar != TG_NO_BAR) || (p->bar == TG_NO_BAR) || !c->taut)
        {
            continue;
        }
        if (((now - c->kick_ms) < TG_KICK_MS) || ((int32_t)(now - c->stun_until) < 0))
        {
            continue;
        }
        c->kick_ms = now;
        const float dir = (fabsf(c->om) < 0.3f) ? 1.0f : ((c->om > 0.0f) ? 1.0f : -1.0f);
        c->om += dir * (TG_KICK / TG_ROPE);
        sfx_(g, TG_SFX_KICK);
    }

    if (g->both_free && ((now - g->both_free_ms) >= TG_GRACE_MS))
    {
        g->phase = TG_PHASE_FALL;
        g->phase_ms = now;
        sfx_(g, TG_SFX_FALL);
    }

    const float rear = fminf(g->c[0].x, g->c[1].x);
    if ((g->phase == TG_PHASE_RUN) && (rear > g->progress))
    {
        g->progress = rear;
    }
    g->meters = tg_metres(g);

    update_camera_(g, dt, false);
    update_bars_(g);
    spawn_(g, now);
    update_hazards_(g, now, dt);
    return false;
}
