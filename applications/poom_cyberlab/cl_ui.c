// SPDX-License-Identifier: MIT
// Screens: category and level menus, the terminal, help, rain and win.
#include "cl_ui.h"
#include "rabbit_art.h"
#include <string.h>

enum
{
    FRAME_MS   = 50,
    TYPE_RATE  = 3, // characters per frame
    PAGE_LINES = 7,
    AFTER_NONE = 0,
    AFTER_RAIN,
    AFTER_WIN
};

// The intro greets the player by this name. Swap it in one place.
#define CL_INTRO_NAME "Operator"

static const char* const categories[CATEGORIES] = {
    "General Skills", "Cryptography", "Forensics", "Web", "Reversing"};

// ------------------------------------------------------------------ text queue
static void push_hist(ClGame* g, const char* s)
{
    if(g->nhist == HIST)
    {
        memmove(g->hist, g->hist + 1, sizeof g->hist[0] * (HIST - 1));
        g->nhist--;
    }
    cl_copy(g->hist[g->nhist++], sizeof g->hist[0], s);
}

static void queue(ClGame* g, const char* s)
{
    if(g->nqueue < QUEUE)
        cl_copy(g->queue[g->nqueue++], sizeof g->queue[0], s);
}

static void queue_lines(ClGame* g, ClLine* l, unsigned n)
{
    for(unsigned i = 0; i < n; i++)
        queue(g, l[i]);
}

static bool typing(const ClGame* g)
{
    return g->qline < g->nqueue;
}

// Moves typed lines into history. Stops at a full page of output.
static void type_step(ClGame* g, unsigned chars)
{
    while(chars && typing(g) && !g->paused)
    {
        const char* line = g->queue[g->qline];
        unsigned len     = (unsigned)strlen(line);
        unsigned take    = len - g->qchar < chars ? len - g->qchar : chars;
        g->qchar         = (uint8_t)(g->qchar + take);
        chars -= take;
        if(g->qchar >= len)
        {
            push_hist(g, line);
            g->qline++;
            g->qchar = 0;
            if(++g->page >= PAGE_LINES && typing(g) && g->screen == SCR_TERM)
                g->paused = true;
            if(!chars)
                break;
            chars--; // a short beat at each line end
        }
    }
    if(!typing(g))
    {
        g->nqueue = g->qline = g->qchar = 0;
        g->blink_from         = g->now;
        if(g->paw_pending)
        {
            g->paw_pending = false;
            g->paw_from    = g->now ? g->now : 1;
        }
    }
}

static void finish_page(ClGame* g)
{
    type_step(g, 2000);
}

// ------------------------------------------------------------------ cases
static void reset_builder(ClGame* g, unsigned cmd)
{
    memset(g->sel, 0, sizeof g->sel);
    unsigned i = cl_cmd_index(&g->world, &g->play, cmd);
    g->sel[0]  = (uint8_t)(i == NONE ? 0 : i);
    g->slot    = 0;
}

static void new_case(ClGame* g)
{
    cl_generate(&g->world, g->level, cl_rand(&g->rng));
    cl_begin(&g->world, &g->play);
    g->nhist = g->nqueue = g->qline = g->qchar = g->page = 0;
    g->paused = g->quit_ask = false;
    g->after  = AFTER_NONE;
    reset_builder(g, C_LS);
    ClLine l[10];
    unsigned n = cl_brief(&g->world, l, 10);
    queue_lines(g, l, n);
    g->screen = SCR_TERM;
}

// ------------------------------------------------------------------ rain
static void drop_reset(ClGame* g, ClDrop* d, bool first)
{
    d->live  = true;
    d->head  = (int8_t)(first ? -(int)(cl_rand(&g->rng) % 9) : -(int)(1 + cl_rand(&g->rng) % 3));
    static const uint8_t speeds[] = {1, 1, 1, 2, 2, 3};
    static const uint8_t peaks[]  = {16, 16, 14, 11, 8};
    d->speed = speeds[cl_rand(&g->rng) % 6];
    d->len   = (uint8_t)(5 + cl_rand(&g->rng) % 6);
    d->peak  = peaks[cl_rand(&g->rng) % 5];
    d->t     = 0;
    for(unsigned i = 0; i < RAIN_ROWS; i++)
        d->cell[i] = gfx_tiny_random(&g->rng);
}

static void add_landers(ClGame* g,
                        const char* text,
                        unsigned row,
                        unsigned from,
                        bool shuffled,
                        unsigned x0)
{
    ClRain* r  = &g->rain;
    unsigned n = (unsigned)strlen(text);
    unsigned k = 0;
    for(unsigned c = 0; c < n && r->nland < LANDERS; c++)
    {
        if(text[c] == ' ')
            continue;
        ClLander* l = &r->land[r->nland++];
        memset(l, 0, sizeof *l);
        l->x   = (uint8_t)(x0 + c * 6 + 1);
        l->row = (uint8_t)row;
        l->ch  = text[c];
        l->len = (uint8_t)(5 + cl_rand(&g->rng) % 4);
        l->head = -1;
        unsigned order = shuffled ? cl_rand(&g->rng) % (n + 1) : c;
        l->start = (uint8_t)(from + order * (shuffled ? 2 : 1) + cl_rand(&g->rng) % 4);
        for(unsigned i = 0; i < RAIN_ROWS; i++)
            l->cell[i] = gfx_tiny_random(&g->rng);
        k++;
    }
}

static unsigned last_start(const ClRain* r, unsigned row)
{
    unsigned m = 0;
    for(unsigned i = 0; i < r->nland; i++)
        if(r->land[i].row == row && r->land[i].start > m)
            m = r->land[i].start;
    return m;
}

static void start_rain(ClGame* g, unsigned unlock)
{
    ClRain* r = &g->rain;
    memset(r, 0, sizeof *r);
    for(unsigned c = 0; c < RAIN_COLS; c++)
        drop_reset(g, &r->drop[c], true);
    char banner[24];
    const char* kind = unlock == U_LSA || unlock == U_LSLA ? "New Option: "
                       : unlock == U_PIPE                ? "New Trick: "
                                                         : "New Command: ";
    cl_copy(banner, sizeof banner, kind);
    cl_cat(banner, sizeof banner, cl_unlock_name(unlock));
    // Centre the banner.
    unsigned len = (unsigned)strlen(banner), pad = (CL_COLS - len) / 2;
    memset(r->row[2], ' ', pad);
    r->row[2][pad] = 0;
    cl_cat(r->row[2], sizeof r->row[2], banner);
    cl_copy(r->row[4], sizeof r->row[4], cl_unlock_info(unlock));
    ClLine l[2];
    unsigned n = cl_after_unlock(&g->world, &g->play, l, 2);
    for(unsigned i = 0; i < n; i++)
        cl_copy(r->row[6 + i], sizeof r->row[0], l[i]);
    add_landers(g, r->row[2], 2, 12, true, 0);
    r->invert_at = (uint8_t)(last_start(r, 2) + 10);
    unsigned t   = r->invert_at + 8u;
    add_landers(g, r->row[4], 4, t, false, 0);
    t = last_start(r, 4) + 6u;
    for(unsigned i = 0; i < n; i++)
    {
        add_landers(g, r->row[6 + i], 6 + i, t, false, 0);
        t = last_start(r, 6 + i) + 4u;
    }
    r->done_at = (uint8_t)(t + 10 < 250 ? t + 10 : 250);
    g->screen  = SCR_RAIN;
}

enum
{
    ART_X  = 4, // rabbit position, on the rain grid
    ART_Y  = 4,
    TEXT_X = 68
};

static bool art_pixel(int x, int y)
{
    x -= ART_X;
    y -= ART_Y;
    if(x < 0 || y < 0 || x >= RABBIT_W || y >= RABBIT_H)
        return false;
    return rabbit_art[y][x >> 3] >> (7 - (x & 7)) & 1u;
}

static bool art_cell(unsigned col, unsigned row)
{
    for(int y = 0; y < 6; y++)
        for(int x = 0; x < 4; x++)
            if(art_pixel((int)col * 4 + x, (int)row * 6 + y))
                return true;
    return false;
}

// The win screen: rain paints the rabbit patch by patch, then the words land.
static void start_win(ClGame* g)
{
    ClRain* r = &g->rain;
    memset(r, 0, sizeof *r);
    r->win       = true;
    r->invert_at = 255;
    for(unsigned c = 0; c < RAIN_COLS; c++)
        drop_reset(g, &r->drop[c], true);
    unsigned last = 0;
    for(unsigned row = 0; row < RAIN_ROWS; row++)
        for(unsigned col = 0; col < RAIN_COLS && r->nland < LANDERS; col++)
        {
            if(!art_cell(col, row))
                continue;
            ClLander* l = &r->land[r->nland++];
            memset(l, 0, sizeof *l);
            l->art  = true;
            l->x    = (uint8_t)(col * 4);
            l->row  = (uint8_t)row;
            l->len  = (uint8_t)(5 + cl_rand(&g->rng) % 4);
            l->head = -1;
            // Fills from the feet up, a little ragged.
            l->start = (uint8_t)(6 + (RAIN_ROWS - row) * 3 + cl_rand(&g->rng) % 6);
            for(unsigned i = 0; i < RAIN_ROWS; i++)
                l->cell[i] = gfx_tiny_random(&g->rng);
            if(l->start + row > last)
                last = l->start + row;
        }
    static const struct
    {
        uint8_t row;
        const char* text;
    } words[] = {{1, "Case"}, {2, "Complete"}, {5, "A: Next"}, {6, "B: Home"}};
    unsigned t = last + 6;
    for(unsigned i = 0; i < 4; i++)
    {
        cl_copy(r->row[words[i].row], sizeof r->row[0], words[i].text);
        add_landers(g, words[i].text, words[i].row, t, false, TEXT_X);
        t = last_start(r, words[i].row) + 3u;
    }
    r->done_at = (uint8_t)(t + 10 < 250 ? t + 10 : 250);
    g->screen  = SCR_WIN;
}

static void rain_step(ClGame* g)
{
    ClRain* r = &g->rain;
    if(r->frame < 255)
        r->frame++;
    bool any = false;
    for(unsigned c = 0; c < RAIN_COLS; c++)
    {
        ClDrop* d = &r->drop[c];
        if(!d->live)
        {
            if(!r->draining && cl_rand(&g->rng) % 10 < 3)
                drop_reset(g, d, false);
            continue;
        }
        any = true;
        if(++d->t % d->speed == 0)
        {
            d->head++;
            d->cell[(d->head + RAIN_ROWS * 4) % RAIN_ROWS] = gfx_tiny_random(&g->rng);
        }
        if(cl_rand(&g->rng) % 14 == 0)
            d->cell[cl_rand(&g->rng) % RAIN_ROWS] = gfx_tiny_random(&g->rng);
        if(d->head - d->len > RAIN_ROWS)
        {
            if(r->draining)
                d->live = false;
            else
                drop_reset(g, d, false);
        }
    }
    for(unsigned i = 0; i < r->nland; i++)
    {
        ClLander* l = &r->land[i];
        if(r->frame < l->start)
            continue;
        if(l->head < RAIN_ROWS + 12)
            l->head++;
        if(cl_rand(&g->rng) % 14 == 0)
            l->cell[cl_rand(&g->rng) % RAIN_ROWS] = gfx_tiny_random(&g->rng);
        if(!l->landed && (l->art ? l->head >= l->row : l->head * 6 + 4 >= l->row * 8))
            l->landed = true;
        if(l->head - l->len <= RAIN_ROWS)
            any = true;
    }
    if(r->draining && !any && !r->win && !r->intro)
    {
        g->screen = SCR_TERM;
        char line[24];
        cl_copy(line, sizeof line, "+ ");
        cl_cat(line, sizeof line, cl_unlock_name(g->play.new_unlock));
        cl_cat(line, sizeof line, " unlocked");
        push_hist(g, line);
        g->play.new_unlock = NONE;
        g->blink_from      = g->now;
        reset_builder(g, cl_cmd_id(&g->world, &g->play, g->sel));
    }
}

static bool rain_landed(const ClRain* r)
{
    for(unsigned i = 0; i < r->nland; i++)
        if(!r->land[i].landed)
            return false;
    return true;
}

static bool rain_landed_title(const ClRain* r)
{
    for(unsigned i = 0; i < r->nland; i++)
        if(r->land[i].row != 255 && !r->land[i].landed)
            return false;
    return true;
}

static unsigned rain_level(int age, unsigned len, unsigned peak)
{
    if(age == 0)
        return 16;
    int f = (int)peak * (int)(len * len - (unsigned)((age - 1) * (age - 1))) / (int)(len * len);
    return f < 3 ? 3 : (unsigned)f;
}

typedef struct
{
    int16_t x0, y0, x1, y1;
} Box;

static bool hits(const Box* b, unsigned n, int x, int y)
{
    for(unsigned i = 0; i < n; i++)
        if(x <= b[i].x1 + 1 && x + 2 >= b[i].x0 - 1 && y <= b[i].y1 + 1 &&
           y + 4 >= b[i].y0 - 1)
            return true;
    return false;
}

static void draw_rain(ClGame* g)
{
    ClRain* r = &g->rain;
    uint8_t* fb = g->fb;
    static Box box[LANDERS + 4]; // static: keeps the task stack small
    unsigned nb = 0;
    bool inv = r->frame >= r->invert_at &&
               !(r->frame - r->invert_at < 6 && (r->frame - r->invert_at) % 2);
    if(inv)
        box[nb++] = (Box){0, 15, CL_W - 1, 24};
    for(unsigned i = 0; i < r->nland; i++)
    {
        const ClLander* l = &r->land[i];
        if(!l->landed || (inv && l->row == 2))
            continue;
        if(l->art)
            box[nb++] = (Box){l->x, (int16_t)(l->row * 6), (int16_t)(l->x + 3),
                              (int16_t)(l->row * 6 + 5)};
        else
            box[nb++] = (Box){(int16_t)(l->x - 2), (int16_t)(l->row * 8 - 1),
                              (int16_t)(l->x + 4), (int16_t)(l->row * 8 + 7)};
    }
    // Fill word gaps once both neighbours have landed.
    for(unsigned row = 4; row < 8; row++)
        for(unsigned c = 1; c + 1 < CL_COLS; c++)
            if(r->row[row][c] == ' ' && r->row[row][c - 1] && r->row[row][c + 1] &&
               r->row[row][c + 1] != ' ')
            {
                bool left = false, right = false;
                for(unsigned i = 0; i < r->nland; i++)
                    if(r->land[i].row == row && r->land[i].landed)
                    {
                        left |= r->land[i].x == (c - 1) * 6 + 1;
                        right |= r->land[i].x == (c + 1) * 6 + 1;
                    }
                if(left && right && nb < LANDERS + 4 && !r->win && !r->intro)
                    box[nb++] = (Box){(int16_t)(c * 6 - 1), (int16_t)(row * 8 - 1),
                                      (int16_t)(c * 6 + 5), (int16_t)(row * 8 + 7)};
            }
    for(unsigned c = 0; c < RAIN_COLS; c++)
    {
        const ClDrop* d = &r->drop[c];
        if(!d->live)
            continue;
        for(int row = 0; row < RAIN_ROWS; row++)
        {
            int age = d->head - row;
            if(age < 0 || age >= d->len)
                continue;
            int x = (int)c * 4, y = row * 6;
            if(!hits(box, nb, x, y))
                gfx_tiny(fb, x, y, d->cell[row], rain_level(age, d->len, d->peak));
        }
    }
    for(unsigned i = 0; i < r->nland; i++)
    {
        const ClLander* l = &r->land[i];
        if(r->frame < l->start)
            continue;
        for(int row = 0; row < RAIN_ROWS; row++)
        {
            int age = l->head - row;
            if(age < 0 || age >= l->len || (l->art && row >= l->row) || row < l->origin)
                continue;
            int y = row * 6;
            if(!hits(box, nb, l->x, y))
                gfx_tiny(fb, l->x, y, l->cell[row], rain_level(age, l->len, 16));
        }
    }
    for(unsigned i = 0; i < nb; i++)
        gfx_fill(fb, box[i].x0, box[i].y0, box[i].x1 - box[i].x0 + 1,
                 box[i].y1 - box[i].y0 + 1, 0);
    if(inv)
        gfx_fill(fb, 0, 16, CL_W, 8, 1);
    for(unsigned i = 0; i < r->nland; i++)
    {
        const ClLander* l = &r->land[i];
        if(!l->landed)
            continue;
        if(l->art)
        {
            for(int y = l->row * 6; y < l->row * 6 + 6; y++)
                for(int x = l->x; x < l->x + 4; x++)
                    if(art_pixel(x, y))
                        gfx_pixel(fb, x, y, true);
        }
        else
            gfx_char(fb, l->x - 1, l->row * 8, l->ch, !(inv && l->row == 2));
    }
    bool blink = (g->frames / 10) % 2 == 0;
    if(r->frame >= r->done_at && !r->draining && blink && !r->intro)
    {
        if(r->win)
            gfx_fill(fb, TEXT_X + 7 * 6 + 1, 48, 5, 7, 1);
        else
            gfx_fill(fb, CL_W - 6, 56, 5, 7, 1);
    }
}


// ------------------------------------------------------------------ intro
// A terminal greets you, the words break apart into rain, and the title
// lands out of it. A skips straight to the menu.
enum
{
    IN_TYPE1 = 16, // first frame of typing
    IN_CHAR  = 2,  // frames per typed character
    IN_HOLD1 = 16,
    IN_HOLD2 = 26
};

static void intro_lines(ClLine a, ClLine b)
{
    cl_copy(a, sizeof(ClLine), "Wake up, ");
    cl_cat(a, sizeof(ClLine), CL_INTRO_NAME);
    cl_cat(a, sizeof(ClLine), ".");
    cl_copy(b, sizeof(ClLine), "A white rabbit waits.");
}

typedef struct
{
    unsigned type2, hold2, dissolve;
} IntroTimes;

static IntroTimes intro_times(void)
{
    ClLine a, b;
    intro_lines(a, b);
    IntroTimes t;
    t.type2    = IN_TYPE1 + (unsigned)strlen(a) * IN_CHAR + IN_HOLD1;
    t.hold2    = t.type2 + (unsigned)strlen(b) * IN_CHAR;
    t.dissolve = t.hold2 + IN_HOLD2;
    return t;
}

static void start_dissolve(ClGame* g)
{
    ClRain* r = &g->rain;
    memset(r, 0, sizeof *r);
    r->intro     = true;
    r->invert_at = 255;
    ClLine a, b;
    intro_lines(a, b);
    cl_copy(r->row[3], sizeof r->row[0], a);
    cl_copy(r->row[4], sizeof r->row[0], b);
    // Every letter lets go and falls as a trail of rain.
    for(unsigned line = 3; line <= 4; line++)
        for(unsigned c = 0; r->row[line][c] && r->nland < LANDERS; c++)
        {
            if(r->row[line][c] == ' ')
                continue;
            ClLander* l = &r->land[r->nland++];
            memset(l, 0, sizeof *l);
            l->x      = (uint8_t)(c * 6 + 1);
            l->row    = 255; // never lands
            l->ch     = r->row[line][c];
            l->origin = (uint8_t)(line * 8 / 6);
            l->head   = (int8_t)(l->origin - 1);
            l->len    = (uint8_t)(5 + cl_rand(&g->rng) % 4);
            l->start  = (uint8_t)(1 + cl_rand(&g->rng) % 16);
            for(unsigned i = 0; i < RAIN_ROWS; i++)
                l->cell[i] = gfx_tiny_random(&g->rng);
        }
    for(unsigned c = 0; c < RAIN_COLS; c++)
        r->drop[c].live = false; // the rain builds up from nothing
    // Then the title lands out of the rain.
    cl_copy(r->row[6], sizeof r->row[0], "");
    add_landers(g, "CyberLab", 3, 34, true, 36);
    r->done_at = (uint8_t)(last_start(r, 3) + 22);
}

static void finish_intro(ClGame* g)
{
    g->screen     = SCR_HOME;
    g->menu       = 0;
    g->blink_from = g->now;
}

static void intro_step(ClGame* g)
{
    IntroTimes t = intro_times();
    if(g->intro < 1000)
        g->intro++;
    if(g->intro == t.dissolve)
        start_dissolve(g);
    if(g->intro > t.dissolve)
    {
        rain_step(g);
        if(g->rain.frame >= g->rain.done_at && rain_landed_title(&g->rain))
            finish_intro(g);
    }
}

static void draw_intro(ClGame* g)
{
    IntroTimes t = intro_times();
    uint8_t* fb  = g->fb;
    ClLine a, b;
    intro_lines(a, b);
    if(g->intro > t.dissolve)
    {
        draw_rain(g);
        // Letters that haven't let go yet.
        for(unsigned i = 0; i < g->rain.nland; i++)
        {
            const ClLander* l = &g->rain.land[i];
            if(l->row == 255 && g->rain.frame < l->start)
                gfx_char(fb, l->x - 1, l->origin == 4 ? 24 : 32, l->ch, true);
        }
        return;
    }
    unsigned n1 = g->intro < IN_TYPE1 ? 0 : (g->intro - IN_TYPE1) / IN_CHAR;
    if(n1 > strlen(a))
        n1 = (unsigned)strlen(a);
    unsigned n2 = g->intro < t.type2 ? 0 : (g->intro - t.type2) / IN_CHAR;
    if(n2 > strlen(b))
        n2 = (unsigned)strlen(b);
    char part[24];
    cl_copy(part, n1 + 1 < sizeof part ? n1 + 1 : sizeof part, a);
    gfx_text(fb, 0, 24, part);
    unsigned crow = 3, ccol = n1;
    if(g->intro >= t.type2)
    {
        cl_copy(part, n2 + 1 < sizeof part ? n2 + 1 : sizeof part, b);
        gfx_text(fb, 0, 32, part);
        crow = 4;
        ccol = n2;
    }
    bool typing_now = (g->intro >= IN_TYPE1 && n1 < strlen(a)) ||
                      (g->intro >= t.type2 && n2 < strlen(b));
    if(typing_now || (g->intro / 10) % 2 == 0)
        gfx_fill(fb, (int)ccol * 6, (int)crow * 8, 5, 7, 1);
}

// ------------------------------------------------------------------ running
static void after_output(ClGame* g)
{
    ClLine l[8];
    if(g->play.won)
    {
        unsigned n = cl_win_lines(&g->world, l, 8);
        queue_lines(g, l, n);
        g->after = AFTER_WIN;
        return;
    }
    if(g->play.new_unlock != NONE)
    {
        g->after = AFTER_RAIN;
        return;
    }
    unsigned n = cl_hint(&g->world, &g->play, l, 8);
    queue_lines(g, l, n);
    // Stuck for a while? A paw print flashes by the entry you need.
    static const uint8_t every[LEVELS] = {3, 6, 10, 0};
    unsigned k = every[g->world.level];
    if(k && g->play.since_progress && g->play.since_progress % k == 0)
        g->paw_pending = true;
}

static void run(ClGame* g)
{
    char cmd[64];
    cl_command_text(&g->world, &g->play, g->sel, cmd, sizeof cmd);
    char line[70];
    cl_copy(line, sizeof line, "$ ");
    cl_cat(line, sizeof line, cmd);
    ClLine l[4];
    unsigned n = cl_wrap(line, "", "  ", l, 4);
    for(unsigned i = 0; i < n; i++)
        push_hist(g, l[i]);
    unsigned id = cl_cmd_id(&g->world, &g->play, g->sel);
    ClLine out[OUT_LINES];
    unsigned m = cl_run(&g->world, &g->play, g->sel, out, OUT_LINES);
    g->page    = 0;
    queue_lines(g, out, m);
    after_output(g);
    // Keep the same command ready, aimed at its first argument.
    if(id == C_EXIT || id == C_SSH)
        id = C_LS;
    reset_builder(g, id);
    if(cl_slots(&g->world, &g->play, g->sel) > 1 && id != C_LS)
        g->slot = 1;
    if(!typing(g))
        g->blink_from = g->now;
}

// ------------------------------------------------------------------ API
void cl_game_init(ClGame* g, uint32_t seed)
{
    memset(g, 0, sizeof *g);
    g->rng    = seed ? seed : 0xC0FFEEu;
    g->screen = SCR_INTRO;
}

bool cl_game_busy(const ClGame* g)
{
    if(g->screen == SCR_INTRO)
        return true;
    if(g->screen == SCR_WIN)
        return !rain_landed(&g->rain) || g->rain.frame < g->rain.done_at;
    return g->screen == SCR_RAIN || typing(g) || g->after != AFTER_NONE;
}

static void cycle(ClGame* g, int dir)
{
    const char* l[MAX_OPTIONS];
    unsigned n = cl_options(&g->world, &g->play, g->sel, g->slot, l, MAX_OPTIONS);
    if(n > MAX_OPTIONS)
        n = MAX_OPTIONS;
    if(n < 2)
        return;
    g->sel[g->slot] = (uint8_t)((g->sel[g->slot] + n + (unsigned)dir) % n);
    for(unsigned s = g->slot + 1u; s < MAX_SLOTS; s++)
        g->sel[s] = 0;
}

static bool term_key(ClGame* g, ClKey key)
{
    if(g->paused)
    {
        g->paused = false;
        g->page   = 0;
        return true;
    }
    if(typing(g))
    {
        if(key == CK_A || key == CK_B)
            finish_page(g);
        return true;
    }
    if(g->after == AFTER_WIN)
        return true;
    if(g->quit_ask)
    {
        g->quit_ask = false;
        if(key == CK_A)
            g->screen = SCR_LEVEL;
        return true;
    }
    unsigned slots = cl_slots(&g->world, &g->play, g->sel);
    switch(key)
    {
        case CK_UP:
            cycle(g, -1);
            break;
        case CK_DOWN:
            cycle(g, 1);
            break;
        case CK_LEFT:
            if(g->slot)
                g->slot--;
            break;
        case CK_RIGHT:
            if(g->slot + 1u < slots)
                g->slot++;
            break;
        case CK_A:
            run(g);
            break;
        case CK_HOLD_A:
            g->help_cmd    = (uint8_t)cl_cmd_id(&g->world, &g->play, g->sel);
            g->back_screen = SCR_TERM;
            g->screen      = SCR_HELP;
            break;
        case CK_B:
            if(g->sel[g->slot])
            {
                g->sel[g->slot] = 0;
                for(unsigned s = g->slot + 1u; s < MAX_SLOTS; s++)
                    g->sel[s] = 0;
            }
            else if(g->slot)
                g->slot--;
            else
                g->quit_ask = true;
            break;
    }
    slots = cl_slots(&g->world, &g->play, g->sel);
    if(g->slot >= slots)
        g->slot = (uint8_t)(slots - 1);
    g->blink_from = g->now;
    return true;
}

bool cl_game_key(ClGame* g, ClKey key)
{
    switch(g->screen)
    {
        case SCR_INTRO:
            (void)key; // any button skips; no prompt on screen
            finish_intro(g);
            return true;
        case SCR_HOME:
            if(key == CK_UP)
                g->menu = (uint8_t)((g->menu + CATEGORIES) % (CATEGORIES + 1));
            else if(key == CK_DOWN)
                g->menu = (uint8_t)((g->menu + 1) % (CATEGORIES + 1));
            else if(key == CK_A || key == CK_RIGHT)
            {
                if(g->menu == CATEGORIES)
                    return false;
                if(g->menu == 0)
                {
                    g->category = 0;
                    g->screen   = SCR_LEVEL;
                    g->menu     = g->level;
                }
            }
            return true;
        case SCR_LEVEL:
            if(key == CK_UP)
                g->menu = (uint8_t)((g->menu + LEVELS - 1) % LEVELS);
            else if(key == CK_DOWN)
                g->menu = (uint8_t)((g->menu + 1) % LEVELS);
            else if(key == CK_B || key == CK_LEFT)
            {
                g->screen = SCR_HOME;
                g->menu   = g->category;
            }
            else if(key == CK_A || key == CK_RIGHT)
            {
                g->level = g->menu;
                new_case(g);
            }
            return true;
        case SCR_HELP:
            g->screen = g->back_screen;
            return true;
        case SCR_RAIN:
            if(key == CK_A || key == CK_B)
            {
                if(!rain_landed(&g->rain))
                {
                    // Skip ahead: every letter lands and the bar goes solid.
                    for(unsigned i = 0; i < g->rain.nland; i++)
                        g->rain.land[i].landed = true;
                    if(g->rain.frame < g->rain.invert_at + 6u)
                        g->rain.frame = (uint8_t)(g->rain.invert_at + 6);
                    g->rain.done_at = g->rain.frame;
                }
                else
                    g->rain.draining = true;
            }
            return true;
        case SCR_WIN:
            if(!rain_landed(&g->rain) || g->rain.frame < g->rain.done_at)
            {
                for(unsigned i = 0; i < g->rain.nland; i++)
                    g->rain.land[i].landed = true;
                if(g->rain.frame < g->rain.done_at)
                    g->rain.frame = g->rain.done_at;
                return true;
            }
            if(key == CK_A)
                new_case(g);
            else if(key == CK_B)
            {
                g->screen = SCR_HOME;
                g->menu   = 0;
            }
            return true;
        default:
            return term_key(g, key);
    }
}

void cl_game_tick(ClGame* g, uint32_t ms)
{
    if(!g->last_frame)
        g->last_frame = ms;
    g->now = ms;
    unsigned steps = 0;
    while(ms - g->last_frame >= FRAME_MS && steps < 20)
    {
        g->last_frame += FRAME_MS;
        g->frames++;
        steps++;
        if(g->screen == SCR_INTRO)
            intro_step(g);
        else if(g->screen == SCR_RAIN || g->screen == SCR_WIN)
            rain_step(g);
        else if(typing(g))
            type_step(g, TYPE_RATE);
        else if(g->screen == SCR_TERM && g->after == AFTER_RAIN)
        {
            g->after = AFTER_NONE;
            start_rain(g, g->play.new_unlock);
        }
        else if(g->screen == SCR_TERM && g->after == AFTER_WIN &&
                ++g->wait >= 30)
        {
            g->after = AFTER_NONE;
            g->wait  = 0;
            start_win(g);
        }
    }
    if(ms - g->last_frame > 1000)
        g->last_frame = ms;
}

// ------------------------------------------------------------------ drawing
static bool blink_on(const ClGame* g)
{
    return ((g->now - g->blink_from) / 500u) % 2 == 0;
}

static void cursor(uint8_t* fb, int col, int row)
{
    gfx_fill(fb, col * 6, row * 8, 5, 7, 1);
}

static void draw_menu(ClGame* g)
{
    uint8_t* fb = g->fb;
    gfx_text(fb, 0, 0, "CyberLab");
    if(blink_on(g))
        cursor(fb, 8, 0);
    if(g->screen == SCR_HOME)
    {
        for(unsigned i = 0; i < CATEGORIES; i++)
        {
            char row[24];
            cl_copy(row, sizeof row, g->menu == i ? "> " : "  ");
            cl_cat(row, sizeof row, categories[i]);
            if(i)
            {
                while(strlen(row) < 17)
                    cl_cat(row, sizeof row, " ");
                cl_cat(row, sizeof row, "Soon");
            }
            gfx_text(fb, 0, (int)(2 + i) * 8, row);
        }
        gfx_text(fb, 0, 56, g->menu == CATEGORIES ? "> Exit" : "  Exit");
        return;
    }
    gfx_text(fb, 0, 8, categories[g->category]);
    for(unsigned i = 0; i < LEVELS; i++)
    {
        char row[24];
        cl_copy(row, sizeof row, g->menu == i ? "> " : "  ");
        cl_cat(row, sizeof row, cl_level_name(i));
        gfx_text(fb, 0, (int)(3 + i) * 8, row);
    }
    static const char* const about[LEVELS] = {
        "2 boxes, step by step", "Kits, gentle nudges", "3 boxes, few hints",
        "No hints at all"};
    gfx_text(fb, 0, 56, about[g->menu]);
}

typedef struct
{
    char text[72];
    uint8_t start[MAX_SLOTS], len[MAX_SLOTS], slots;
} Prompt;

static void build_prompt(const ClGame* g, Prompt* p)
{
    const ClWorld* w = &g->world;
    const ClPlay* pl = &g->play;
    unsigned cmd     = cl_cmd_id(w, pl, g->sel);
    p->slots         = (uint8_t)cl_slots(w, pl, g->sel);
    cl_copy(p->text, sizeof p->text, "$ ");
    for(unsigned s = 0; s < p->slots; s++)
    {
        const char* l[MAX_OPTIONS];
        unsigned n = cl_options(w, pl, g->sel, s, l, MAX_OPTIONS);
        const char* label =
            g->sel[s] < n && g->sel[s] < MAX_OPTIONS ? l[g->sel[s]] : "?";
        if(!*label)
            label = s == g->slot ? "_" : "";
        if(s && *label && !(cmd == C_RUN && s == 1))
            cl_cat(p->text, sizeof p->text, " ");
        p->start[s] = (uint8_t)strlen(p->text);
        cl_cat(p->text, sizeof p->text, label);
        p->len[s] = (uint8_t)(strlen(p->text) - p->start[s]);
        if(cmd == C_GCC && s == 1 && strcmp(label, "?"))
        {
            char out[16];
            cl_copy(out, sizeof out, label);
            char* dot = strrchr(out, '.');
            if(dot)
                *dot = 0;
            cl_cat(p->text, sizeof p->text, " -o ");
            cl_cat(p->text, sizeof p->text, out);
        }
    }
}

// A small paw print: three toes over a pad.
static void paw(uint8_t* fb, int x, int y)
{
    static const uint8_t rows[5] = {0x15, 0x00, 0x0E, 0x1F, 0x0E};
    for(int r = 0; r < 5; r++)
        for(int c = 0; c < 5; c++)
            if(rows[r] >> (4 - c) & 1u)
                gfx_pixel(fb, x + c, y + 1 + r, true);
}

static bool paw_on(const ClGame* g)
{
    if(!g->paw_from)
        return false;
    uint32_t t = g->now - g->paw_from;
    return t < 1200 && (t / 300) % 2 == 0; // two flashes
}

static void draw_term(ClGame* g)
{
    uint8_t* fb = g->fb;
    bool idle   = !typing(g) && g->after == AFTER_NONE && g->screen == SCR_TERM;
    unsigned rows = idle ? 5 : (g->paused ? 7 : 8);
    // History plus the line being typed.
    unsigned total = g->nhist + (typing(g) && !g->paused ? 1u : 0u);
    unsigned first = total > rows ? total - rows : 0;
    for(unsigned i = first, row = 0; i < total; i++, row++)
    {
        if(i < g->nhist)
            gfx_text(fb, 0, (int)row * 8, g->hist[i]);
        else
        {
            char part[24];
            cl_copy(part, (unsigned)g->qchar + 1u < sizeof part ? g->qchar + 1u : sizeof part,
                    g->queue[g->qline]);
            gfx_text(fb, 0, (int)row * 8, part);
            cursor(fb, (int)strlen(part), (int)row);
        }
    }
    if(g->paused)
    {
        static const char more[] = "-- More: press A --";
        gfx_fill(fb, 0, 56, CL_W, 8, 1);
        for(unsigned c = 0; more[c]; c++)
            gfx_char(fb, 6 + (int)c * 6, 56, more[c], false);
        return;
    }
    if(!idle)
        return;
    if(g->quit_ask)
    {
        gfx_text(fb, 0, 48, "Leave this case?");
        gfx_text(fb, 0, 56, "A: Yes  B: No");
        return;
    }
    Prompt p;
    build_prompt(g, &p);
    unsigned len = (unsigned)strlen(p.text);
    unsigned end = p.start[g->slot] + p.len[g->slot];
    unsigned off = end + 1 > CL_COLS ? end + 1 - CL_COLS : 0;
    if(off > p.start[g->slot])
        off = p.start[g->slot];
    for(unsigned c = off; c < len && c - off < CL_COLS; c++)
        gfx_char(fb, (int)(c - off) * 6, 48, p.text[c], true);
    // The chosen slot is inverted.
    int sx = (int)(p.start[g->slot] - off) * 6;
    gfx_fill(fb, sx - 1, 48, p.len[g->slot] * 6 + 1, 8, 2);
    if(len - off < CL_COLS && blink_on(g))
        cursor(fb, (int)(len - off) + 1, 6);
    // Neighbouring choices above and below, like a reel.
    const char* l[MAX_OPTIONS];
    unsigned n = cl_options(&g->world, &g->play, g->sel, g->slot, l, MAX_OPTIONS);
    if(n > MAX_OPTIONS)
        n = MAX_OPTIONS;
    if(n > 1)
    {
        unsigned cur = g->sel[g->slot];
        const char* prev = l[(cur + n - 1) % n];
        const char* next = l[(cur + 1) % n];
        if(n > 2 || cur == 1)
        {
            gfx_text(fb, sx, 40, *prev ? prev : "_");
        }
        if(n > 2 || cur == 0)
            gfx_text(fb, sx, 56, *next ? next : "_");
    }
    if(n && paw_on(g))
    {
        unsigned want = cl_paw(&g->world, &g->play);
        const char* name = want == CL_PAW_UP ? ".."
                           : want == NONE    ? NULL
                                             : g->world.node[want].name;
        unsigned cur = g->sel[g->slot];
        if(name && cur < n)
        {
            const char* shown[3] = {n > 1 ? l[(cur + n - 1) % n] : NULL, l[cur],
                                    n > 1 ? l[(cur + 1) % n] : NULL};
            static const int ys[3] = {40, 48, 56};
            for(unsigned i = 0; i < 3; i++)
                if(shown[i] && !strcmp(shown[i], name))
                {
                    int px = sx + (int)strlen(shown[i]) * 6 + (i == 1 ? 8 : 2);
                    if(px > CL_W - 6)
                        px = CL_W - 6;
                    paw(fb, px, ys[i]);
                    break;
                }
        }
    }
}

static void draw_help(ClGame* g)
{
    uint8_t* fb = g->fb;
    static const char* const names[CMDS] = {
        "ls",   "cd",        "cat", "pwd",      "ssh", "exit", "grep",
        "strings", "exiftool", "unzip", "echo", "base64", "git", "curl",
        "nc",   "sudo",      "gcc", "./",       "wget"};
    char head[24];
    cl_copy(head, sizeof head, "Help: ");
    if(g->help_cmd < CMDS)
        cl_cat(head, sizeof head, names[g->help_cmd]);
    gfx_fill(fb, 0, 0, CL_W, 8, 1);
    for(unsigned c = 0; head[c]; c++)
        gfx_char(fb, 1 + (int)c * 6, 0, head[c], false);
    for(unsigned i = 0; i < 4; i++)
    {
        const char* line = cl_help(g->help_cmd, i);
        if(line)
            gfx_text(fb, 0, (int)(2 + i) * 8, line);
    }
    gfx_text(fb, 0, 56, "Any button: Back");
}

void cl_game_draw(ClGame* g)
{
    gfx_clear(g->fb);
    switch(g->screen)
    {
        case SCR_INTRO:
            draw_intro(g);
            break;
        case SCR_HOME:
        case SCR_LEVEL:
            draw_menu(g);
            break;
        case SCR_HELP:
            draw_help(g);
            break;
        case SCR_RAIN:
        case SCR_WIN:
            draw_rain(g);
            break;
        case SCR_TERM:
            draw_term(g);
            break;
    }
}
