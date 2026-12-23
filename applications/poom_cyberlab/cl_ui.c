// SPDX-License-Identifier: MIT
// Screens: opening, start menu, the terminal, help, rain and win.
#include "cl_ui.h"
#include "rabbit_art.h"
#include <string.h>

enum
{
    FRAME_MS   = 50,
    TYPE_RATE  = 4, // characters per frame
    PAGE_LINES = 7,
    AFTER_NONE = 0,
    AFTER_RAIN,
    AFTER_WIN
};

static const char* const categories[CATEGORIES] = {"General Skills", "Cryptography",
                                                   "Forensics", "Reverse Engineering"};
// The engine's category behind each one, or NONE while it's locked.
static const uint8_t category_id[CATEGORIES] = {CAT_GENERAL, NONE, CAT_FORENSICS, NONE};

// What the Category field rolls through.
static const char* const picks[PICKS] = {"Mixed",     "General Skills",      "Cryptography",
                                         "Forensics", "Reverse Engineering", "Custom"};
enum
{
    PICK_CUSTOM    = PICKS - 1,
    ROLL           = 4, // frames a value takes to roll into place
    FIRST_SETTINGS = LEVELS,
    FIRST_EXIT,
    FIRSTS,
    SET_SOUND = 0,
    SET_VOLUME,
    SET_LIGHTS,
    SET_BRIGHT,
    SET_BACK,
    SET_ROWS
};

// The ./ menu's first part: the four levels, then settings and exit.
static const char* const firsts[FIRSTS] = {"alpha", "bravo", "charlie", "delta",
                                           "echo",  "settings", "exit"};
static const char* const first_about[FIRSTS] = {
    "2 boxes, step by step", "Kits, gentle nudges.", "3 boxes, few hints.",
    "No hints at all.",       "Scan, exploit, own.",  "Sound and lights.",
    "Leave CyberLab."};
// Its second part: the category number.
static const char* const pick_keys[PICKS] = {"1", "2", "3", "4", "5", "6"};
static const char* const pick_about[PICKS] = {
    "Any category.",          "Files, folders, logs.", "Coming soon.",
    "Peel the evidence.",    "Coming soon.",          "Pick your own mix."};

// Categories that aren't built yet show a padlock.
static bool cat_locked(unsigned c)
{
    return c >= CATEGORIES || category_id[c] == NONE;
}

static bool pick_locked(unsigned p)
{
    return p >= 1 && p <= CATEGORIES && cat_locked(p - 1);
}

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
// How many history rows the terminal shows now, and how many there are.
static unsigned term_rows(const ClGame* g, unsigned* total)
{
    bool idle = !typing(g) && g->after == AFTER_NONE && g->screen == SCR_TERM;
    *total    = g->nhist + (typing(g) && !g->paused ? 1u : 0u);
    return idle ? 5 : (g->paused ? 7 : 8);
}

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
            g->sfx |= SFX_PAW;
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

// The ./ command as it stands, like "bravo-2".
static void exe_name(const ClGame* g, char* buf, unsigned size)
{
    cl_copy(buf, size, firsts[g->first < FIRSTS ? g->first : 0]);
    if(g->first < LEVELS)
    {
        cl_cat(buf, size, "-");
        cl_cat(buf, size, pick_keys[g->pick < PICKS ? g->pick : 0]);
    }
}

// exe: when started from the ./ menu, its command and a loading line come
// first; NULL for the next case after a win.
// The category for the next case: the one picked, or a random one of the
// built categories that Mixed or Custom covers.
static unsigned case_category(ClGame* g)
{
    unsigned mask;
    if(g->pick == PICK_CUSTOM)
        mask = g->cust_mask;
    else if(g->pick == 0)
        mask = (1u << CATEGORIES) - 1;
    else
        mask = 1u << (g->pick - 1);
    uint8_t cand[CATEGORIES];
    unsigned n = 0;
    for(unsigned c = 0; c < CATEGORIES; c++)
        if((mask >> c & 1u) && !cat_locked(c))
            cand[n++] = category_id[c];
    return n ? cand[cl_rand(&g->rng) % n] : CAT_GENERAL;
}

static void new_case(ClGame* g, const char* exe)
{
    unsigned cat = case_category(g);
    cl_generate_in(&g->world, cat, g->level, cl_rand(&g->rng));
    cl_begin(&g->world, &g->play);
    g->nhist = g->nqueue = g->qline = g->qchar = g->page = 0;
    g->paused = g->quit_ask = false;
    g->after  = AFTER_NONE;
    g->scroll = 0;
    reset_builder(g, C_LS);
    if(exe)
    {
        char line[32];
        cl_copy(line, sizeof line, "$ ./");
        cl_cat(line, sizeof line, exe);
        push_hist(g, line);
        cl_copy(line, sizeof line, "Loading ");
        cl_cat(line, sizeof line, exe);
        cl_cat(line, sizeof line, "...");
        queue(g, line);
        queue(g, "");
    }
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
                       : unlock == U_PIPE                ? "New Operator: "
                                                         : "New Command: ";
    if(strlen(kind) + strlen(cl_unlock_name(unlock)) > CL_COLS)
        kind = "New: "; // searchsploit is long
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
    r->banner    = true;
    r->bars      = (uint8_t)(1u << 4 | 1u << 6 | 1u << 7);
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
    g->sfx |= SFX_UNLOCK;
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
    r->bars      = (uint8_t)(1u << 1 | 1u << 2); // "Case" and "Complete"
    r->bar_x0    = TEXT_X;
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
    g->sfx |= SFX_WIN;
}

static bool rain_landed(const ClRain* r);

// Back to the terminal after a kit unlock, with a line saying what's new.
static void rain_finish(ClGame* g)
{
    g->screen = SCR_TERM;
    char line[24];
    cl_copy(line, sizeof line, "+ ");
    cl_cat(line, sizeof line, cl_unlock_name(g->play.new_unlock));
    cl_cat(line, sizeof line, strlen(line) > 10 ? " ready" : " unlocked");
    push_hist(g, line);
    g->play.new_unlock = NONE;
    g->blink_from      = g->now;
    reset_builder(g, cl_cmd_id(&g->world, &g->play, g->sel));
}

static void rain_step(ClGame* g)
{
    ClRain* r = &g->rain;
    if(r->frame < 60000)
        r->frame++;
    // Once the rabbit and the words are down, the rain stops and drains off.
    if(r->win && r->frame >= r->done_at && rain_landed(r))
        r->draining = true;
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
    // A text row gets its white bar once every letter in it has landed.
    for(unsigned row = 0; row < 8; row++)
    {
        if(!(r->bars >> row & 1u) || r->bar_from[row])
            continue;
        bool some = false, all = true;
        for(unsigned i = 0; i < r->nland; i++)
            if(!r->land[i].art && r->land[i].row == row)
            {
                some = true;
                all &= r->land[i].landed;
            }
        if(some && all)
            r->bar_from[row] = r->frame;
    }
    if(r->draining && !any && !r->win)
        rain_finish(g);
}

static bool rain_landed(const ClRain* r)
{
    for(unsigned i = 0; i < r->nland; i++)
        if(!r->land[i].landed)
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

static Box box[LANDERS + 4]; // static: keeps the task stack small

// The ambient drops, skipping any glyph that would touch a box.
static void draw_drops(ClGame* g, unsigned nb)
{
    const ClRain* r = &g->rain;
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
                gfx_tiny(g->fb, x, y, d->cell[row], rain_level(age, d->len, d->peak));
        }
    }
}

// A bar flashes twice as it appears, then stays.
static bool bar_shown(uint16_t frame, uint16_t from)
{
    unsigned d = (unsigned)(frame - from);
    return d >= 6 || d % 2 == 0;
}

static void draw_rain(ClGame* g)
{
    ClRain* r = &g->rain;
    uint8_t* fb = g->fb;
    unsigned nb = 0;
    // Which rows sit on a white bar this frame, and how wide each bar is.
    bool inv[8] = {false};
    int bx0[8] = {0}, bx1[8] = {0};
    if(r->banner && r->frame >= r->invert_at && bar_shown(r->frame, r->invert_at))
    {
        inv[2] = true;
        bx1[2] = CL_W - 1;
    }
    for(unsigned row = 0; row < 8; row++)
    {
        if(inv[row] || !(r->bars >> row & 1u) || !r->bar_from[row] ||
           !bar_shown(r->frame, r->bar_from[row]))
            continue;
        int first = -1, last = -1;
        for(int c = 0; r->row[row][c]; c++)
            if(r->row[row][c] != ' ')
            {
                if(first < 0)
                    first = c;
                last = c;
            }
        if(first < 0)
            continue;
        inv[row] = true;
        bx0[row] = r->bar_x0 + first * 6 - 2;
        bx1[row] = r->bar_x0 + last * 6 + 6;
    }
    for(unsigned row = 0; row < 8; row++)
        if(inv[row])
            box[nb++] = (Box){(int16_t)bx0[row], (int16_t)(row * 8 - 1), (int16_t)bx1[row],
                              (int16_t)(row * 8 + 8)};
    for(unsigned i = 0; i < r->nland; i++)
    {
        const ClLander* l = &r->land[i];
        if(!l->landed || (!l->art && inv[l->row]))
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
                if(left && right && nb < LANDERS + 4 && !r->win)
                    box[nb++] = (Box){(int16_t)(c * 6 - 1), (int16_t)(row * 8 - 1),
                                      (int16_t)(c * 6 + 5), (int16_t)(row * 8 + 7)};
            }
    draw_drops(g, nb);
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
    for(unsigned row = 0; row < 8; row++)
        if(inv[row])
            gfx_fill(fb, bx0[row], (int)row * 8, bx1[row] - bx0[row] + 1, 8, 1);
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
            gfx_char(fb, l->x - 1, l->row * 8, l->ch, !inv[l->row]);
    }
    bool blink = (g->frames / 10) % 2 == 0;
    if(r->frame >= r->done_at && (!r->draining || r->win) && blink)
    {
        if(r->win)
            gfx_fill(fb, TEXT_X + 7 * 6 + 1, 48, 5, 7, 1);
        else
            gfx_fill(fb, CL_W - 6, 56, 5, 7, 1);
    }
}


// ------------------------------------------------------------------ intro
// A boot log types itself out, then rain wipes the words away and uncovers
// a large title in their place. Any button skips to the menu.
enum
{
    IN_START = 16, // frames of blinking cursor before the first letter
    IN_ROWS  = 6,
    IN_Y     = 8,  // top of the first log row
    TITLE_X  = 17, // "CyberLab" at twice the size: 8 x 12 px, last gap trimmed
    TITLE_Y  = 22,
    TITLE_W  = 8 * 12 - 2,
    TITLE_H  = 14,
    IN_HOLD  = 40 // frames the title stays after the wipe, two LED breaths
};

static const char title[] = "CyberLab";

// Each step types text onto a row at a rate (frames per letter), or with no
// text, waits that many frames with the cursor blinking.
static const struct
{
    uint8_t row, rate;
    const char* text;
} boot[] = {{0, 2, "Terminal online"},
            {1, 2, "Authenticating login"},
            {2, 10, "..."},
            {2, 6, NULL},
            {2, 2, "Successful"},
            {2, 18, NULL},
            {3, 2, "1 New Message:"},
            {3, 18, NULL},
            {4, 2, "Follow the white"},
            {5, 2, "rabbit"},
            {5, 9, "..."},
            {5, 30, NULL}};
enum
{
    BOOT_STEPS = sizeof boot / sizeof boot[0]
};

typedef struct
{
    ClLine row[IN_ROWS];
    unsigned crow, ccol;
    bool cursor;
} BootView;

static unsigned boot_length(void)
{
    unsigned t = IN_START;
    for(unsigned i = 0; i < BOOT_STEPS; i++)
        t += boot[i].text ? (unsigned)strlen(boot[i].text) * boot[i].rate : boot[i].rate;
    return t;
}

static void boot_view(unsigned f, BootView* v)
{
    memset(v, 0, sizeof *v);
    v->cursor = (f / 8) % 2 == 0;
    if(f < IN_START)
        return;
    unsigned t = f - IN_START;
    for(unsigned i = 0; i < BOOT_STEPS; i++)
    {
        char* row = v->row[boot[i].row];
        size_t have = strlen(row);
        v->crow     = boot[i].row;
        v->ccol     = (unsigned)have;
        if(!boot[i].text)
        {
            if(t < boot[i].rate)
            {
                v->cursor = (t / 6) % 2 == 0;
                return;
            }
            t -= boot[i].rate;
            continue;
        }
        size_t n = strlen(boot[i].text);
        if(t < n * boot[i].rate)
        {
            size_t k = t / boot[i].rate + 1; // letters typed so far
            if(have + k >= sizeof(ClLine))
                k = sizeof(ClLine) - 1 - have;
            memcpy(row + have, boot[i].text, k);
            row[have + k] = 0;
            v->ccol       = (unsigned)(have + k);
            v->cursor     = true; // solid while typing
            return;
        }
        cl_cat(row, sizeof(ClLine), boot[i].text);
        t -= (unsigned)(n * boot[i].rate);
    }
    v->ccol   = (unsigned)strlen(v->row[v->crow]);
    v->cursor = false;
}

// How many letters of the boot log are on screen at frame f.
static unsigned boot_typed(unsigned f)
{
    BootView v;
    boot_view(f, &v);
    unsigned n = 0;
    for(unsigned r = 0; r < IN_ROWS; r++)
        n += (unsigned)strlen(v.row[r]);
    return n;
}

static void finish_intro(ClGame* g)
{
    g->screen     = SCR_MENU;
    g->field      = 0;
    g->blink_from = g->now;
}

static void intro_step(ClGame* g)
{
    unsigned len = boot_length();
    unsigned was = g->intro;
    if(g->intro < 2000)
        g->intro++;
    // A soft click for each letter of the boot log.
    if(g->intro <= len && boot_typed(g->intro) > boot_typed(was))
        g->sfx |= SFX_TYPE;
    if(g->intro == len)
    {
        // The rain starts with the log still on screen.
        ClRain* r = &g->rain;
        memset(r, 0, sizeof *r);
        r->invert_at = 255;
        for(unsigned c = 0; c < RAIN_COLS; c++)
            drop_reset(g, &r->drop[c], true);
        memset(g->reveal, 0, sizeof g->reveal);
        g->wipe_done = 0;
    }
    if(g->intro <= len)
        return;
    rain_step(g);
    bool all = true;
    for(unsigned c = 0; c < RAIN_COLS; c++)
    {
        const ClDrop* d = &g->rain.drop[c];
        int tip         = (d->head + 1) * 6; // first pixel below the drop's tip
        if(d->live && tip > g->reveal[c])
            g->reveal[c] = (uint8_t)(tip > CL_H ? CL_H : tip);
        if(g->reveal[c] < CL_H)
            all = false;
    }
    if(all && !g->wipe_done)
    {
        g->wipe_done = g->intro;
        g->sfx |= SFX_TITLE;
    }
    if(g->wipe_done && g->intro >= g->wipe_done + IN_HOLD)
        finish_intro(g);
}

static bool title_pixel(int x, int y)
{
    x -= TITLE_X;
    y -= TITLE_Y;
    if(x < 0 || y < 0 || x >= TITLE_W || y >= TITLE_H)
        return false;
    unsigned ch = (unsigned)x / 12u;
    return gfx_glyph(title[ch], (x % 12) / 2, y / 2);
}

static void draw_intro(ClGame* g)
{
    uint8_t* fb  = g->fb;
    unsigned len = boot_length();
    BootView v;
    boot_view(g->intro < len ? g->intro : len, &v);
    if(g->intro <= len)
    {
        for(unsigned r = 0; r < IN_ROWS; r++)
            gfx_text(fb, 0, IN_Y + (int)r * 8, v.row[r]);
        if(v.cursor)
            gfx_fill(fb, (int)v.ccol * 6, IN_Y + (int)v.crow * 8, 5, 7, 1);
        return;
    }
    // Rain keeps clear of letters it hasn't reached and of uncovered title.
    unsigned nb = 0;
    for(unsigned r = 0; r < IN_ROWS; r++)
        for(unsigned c = 0; v.row[r][c]; c++)
        {
            int x = (int)c * 6, y = IN_Y + (int)r * 8;
            int lo = g->reveal[x / 4] < g->reveal[(x + 4) / 4] ? g->reveal[x / 4]
                                                                : g->reveal[(x + 4) / 4];
            if(v.row[r][c] != ' ' && lo <= y + 6 && nb < LANDERS + 4)
                box[nb++] = (Box){(int16_t)(x - 1), (int16_t)(y - 1), (int16_t)(x + 5),
                                  (int16_t)(y + 7)};
        }
    for(unsigned c = 0; c < RAIN_COLS && nb < LANDERS + 4; c++)
    {
        int x = (int)c * 4;
        if(x + 3 < TITLE_X || x >= TITLE_X + TITLE_W || g->reveal[c] <= TITLE_Y)
            continue;
        int bottom = g->reveal[c] < TITLE_Y + TITLE_H ? g->reveal[c] : TITLE_Y + TITLE_H;
        box[nb++] = (Box){(int16_t)x, TITLE_Y - 1, (int16_t)(x + 3), (int16_t)bottom};
    }
    draw_drops(g, nb);
    // What's left of the log sits below the wipe; the title shows above it.
    for(unsigned r = 0; r < IN_ROWS; r++)
        for(unsigned c = 0; v.row[r][c]; c++)
            for(int col = 0; col < 5; col++)
                for(int row = 0; row < 7; row++)
                {
                    int x = (int)c * 6 + col, y = IN_Y + (int)r * 8 + row;
                    if(gfx_glyph(v.row[r][c], col, row) && y >= g->reveal[x / 4])
                        gfx_pixel(fb, x, y, true);
                }
    for(int y = TITLE_Y; y < TITLE_Y + TITLE_H; y++)
        for(int x = TITLE_X; x < TITLE_X + TITLE_W; x++)
            if(y < g->reveal[x / 4] && title_pixel(x, y))
                gfx_pixel(fb, x, y, true);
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
    static const uint8_t every[LEVELS] = {3, 6, 10, 0, 0};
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
    g->scroll  = 0;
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
    g->rng       = seed ? seed : 0xC0FFEEu;
    g->screen    = SCR_INTRO;
    g->cust_mask = 1; // General Skills ticked
    g->set       = (ClSettings){true, true, 3, 3};
}

bool cl_game_cursor_lit(const ClGame* g)
{
    if(g->screen != SCR_INTRO || g->intro > boot_length())
        return false;
    BootView v;
    boot_view(g->intro, &v);
    return v.cursor;
}

bool cl_game_busy(const ClGame* g)
{
    if(g->screen == SCR_INTRO)
        return true;
    if(g->screen == SCR_WIN)
        return !rain_landed(&g->rain) || g->rain.frame < g->rain.done_at;
    return g->screen == SCR_RAIN || typing(g) || g->after != AFTER_NONE || g->roll_t;
}

uint16_t cl_game_take_sfx(ClGame* g)
{
    uint16_t s = g->sfx;
    g->sfx     = 0;
    return s;
}

static void start_roll(ClGame* g, unsigned what, unsigned old, int dir)
{
    g->roll_what = (uint8_t)what;
    g->roll_old  = (uint8_t)old;
    g->roll_dir  = (int8_t)dir;
    g->roll_t    = 1;
}

static void note(ClGame* g, const char* s)
{
    g->note       = s;
    g->note_until = g->now + 1500;
}

static void to_menu(ClGame* g)
{
    g->screen     = SCR_MENU;
    g->quit_ask   = false;
    g->roll_t     = 0;
    g->blink_from = g->now;
}

// Run the ./ command: the level comes from its first part.
static void launch(ClGame* g)
{
    char exe[16];
    g->level = g->first < LEVELS ? g->first : 0;
    exe_name(g, exe, sizeof exe);
    g->sfx |= SFX_RUN;
    new_case(g, exe);
}

static void cycle(ClGame* g, int dir)
{
    const char* l[MAX_OPTIONS];
    unsigned n = cl_options(&g->world, &g->play, g->sel, g->slot, l, MAX_OPTIONS);
    if(n > MAX_OPTIONS)
        n = MAX_OPTIONS;
    if(n < 2)
        return;
    start_roll(g, 2, g->sel[g->slot], dir);
    g->sel[g->slot] = (uint8_t)((g->sel[g->slot] + n + (unsigned)dir) % n);
    for(unsigned s = g->slot + 1u; s < MAX_SLOTS; s++)
        g->sel[s] = 0;
}

static bool term_key(ClGame* g, ClKey key)
{
    g->roll_t = 0;
    // Hold B with Up/Down to scroll back through the terminal.
    if(key == CK_SCROLL_UP || key == CK_SCROLL_DOWN)
    {
        unsigned total, rows = term_rows(g, &total);
        unsigned most = total > rows ? total - rows : 0;
        if(key == CK_SCROLL_UP && g->scroll < most)
            g->scroll++;
        else if(key == CK_SCROLL_DOWN && g->scroll)
            g->scroll--;
        return true;
    }
    // Any arrow while scrolled back just jumps to the bottom again.
    if(g->scroll)
    {
        g->scroll = 0;
        if(key == CK_UP || key == CK_DOWN || key == CK_LEFT || key == CK_RIGHT)
            return true;
    }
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
            to_menu(g);
        return true;
    }
    unsigned slots = cl_slots(&g->world, &g->play, g->sel);
    switch(key)
    {
        case CK_UP:
            cycle(g, -1);
            g->sfx |= SFX_KEY;
            break;
        case CK_DOWN:
            cycle(g, 1);
            g->sfx |= SFX_KEY;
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
            g->sfx |= SFX_RUN;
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
        case CK_SCROLL_UP:
        case CK_SCROLL_DOWN:
            break; // handled above
    }
    slots = cl_slots(&g->world, &g->play, g->sel);
    if(g->slot >= slots)
        g->slot = (uint8_t)(slots - 1);
    g->blink_from = g->now;
    return true;
}

// The ./ menu: a pretend command. Left/Right move between its two parts,
// Up/Down roll the part like the in-game reel, A runs it, B asks before
// leaving CyberLab.
static bool menu_key(ClGame* g, ClKey key)
{
    if(g->quit_ask)
    {
        g->quit_ask = false;
        return key != CK_A && key != CK_HOLD_A;
    }
    int dir = key == CK_DOWN ? 1 : key == CK_UP ? -1 : 0;
    if(dir && g->field == 0)
    {
        unsigned old = g->first;
        g->first     = (uint8_t)((g->first + FIRSTS + dir) % FIRSTS);
        start_roll(g, 0, old, dir);
        g->sfx |= SFX_KEY;
    }
    else if(dir)
    {
        unsigned old = g->pick;
        g->pick      = (uint8_t)((g->pick + PICKS + dir) % PICKS);
        start_roll(g, 1, old, dir);
        g->sfx |= SFX_KEY;
    }
    else if(key == CK_LEFT && g->field)
    {
        g->field--;
        g->sfx |= SFX_KEY;
    }
    else if(key == CK_RIGHT && g->field < 1 && g->first < LEVELS)
    {
        g->field++;
        g->sfx |= SFX_KEY;
    }
    else if(key == CK_A || key == CK_HOLD_A)
    {
        if(g->first == FIRST_SETTINGS)
        {
            g->screen  = SCR_SETTINGS;
            g->set_row = 0;
            g->sfx |= SFX_RUN;
        }
        else if(g->first == FIRST_EXIT)
            return false;
        else if(g->pick == PICK_CUSTOM)
        {
            g->screen   = SCR_CUSTOM;
            g->cust_row = 0;
            g->note     = NULL;
            g->sfx |= SFX_RUN;
        }
        else if(pick_locked(g->pick))
        {
            note(g, "Coming soon.");
            g->sfx |= SFX_ERROR;
        }
        else
            launch(g);
    }
    else if(key == CK_B)
        g->quit_ask = true;
    if(g->first >= LEVELS)
        g->field = 0; // settings and exit take no category
    if(!dir)
        g->roll_t = 0;
    g->blink_from = g->now;
    return true;
}

// Custom: tick the categories to mix, then Start. B goes back.
static bool custom_key(ClGame* g, ClKey key)
{
    unsigned rows = CATEGORIES + 1; // the categories, then Start
    if(key == CK_UP)
        g->cust_row = (uint8_t)((g->cust_row + rows - 1) % rows);
    else if(key == CK_DOWN)
        g->cust_row = (uint8_t)((g->cust_row + 1) % rows);
    else if(key == CK_A || key == CK_HOLD_A)
    {
        if(g->cust_row == CATEGORIES)
        {
            if(g->cust_mask)
            {
                launch(g);
                return true;
            }
            note(g, "Tick one first");
            g->sfx |= SFX_ERROR;
        }
        else if(cat_locked(g->cust_row))
        {
            note(g, "Coming soon");
            g->sfx |= SFX_ERROR;
        }
        else
            g->cust_mask ^= (uint8_t)(1u << g->cust_row);
    }
    else if(key == CK_B || key == CK_LEFT)
        to_menu(g);
    if(key == CK_UP || key == CK_DOWN || key == CK_A)
        g->sfx |= SFX_KEY;
    g->blink_from = g->now;
    return true;
}

// Settings: Up/Down pick a row, Left/Right (or A) change it, B goes back.
static bool settings_key(ClGame* g, ClKey key)
{
    ClSettings* s = &g->set;
    if(key == CK_UP)
        g->set_row = (uint8_t)((g->set_row + SET_ROWS - 1) % SET_ROWS);
    else if(key == CK_DOWN)
        g->set_row = (uint8_t)((g->set_row + 1) % SET_ROWS);
    else if(key == CK_B || (g->set_row == SET_BACK && (key == CK_A || key == CK_HOLD_A)))
    {
        to_menu(g);
        return true;
    }
    else if(key == CK_LEFT || key == CK_RIGHT || key == CK_A)
    {
        int d = key == CK_LEFT ? -1 : 1;
        switch(g->set_row)
        {
            case SET_SOUND:
                s->sound = !s->sound;
                break;
            case SET_LIGHTS:
                s->lights = !s->lights;
                break;
            case SET_VOLUME:
            case SET_BRIGHT:
            {
                uint8_t* v = g->set_row == SET_VOLUME ? &s->volume : &s->bright;
                int nv     = key == CK_A ? (*v % 5) + 1 : *v + d;
                if(nv >= 1 && nv <= 5)
                    *v = (uint8_t)nv;
                break;
            }
            default:
                break;
        }
        g->set_dirty = true;
    }
    g->sfx |= SFX_KEY; // also lets you hear the new volume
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
        case SCR_MENU:
            return menu_key(g, key);
        case SCR_CUSTOM:
            return custom_key(g, key);
        case SCR_SETTINGS:
            return settings_key(g, key);
        case SCR_HELP:
            g->screen = g->back_screen;
            return true;
        case SCR_RAIN:
            // A or B skips the unlock scene and goes straight back to the
            // terminal. The lights carry on by themselves.
            if(key == CK_A || key == CK_B || key == CK_HOLD_A)
                rain_finish(g);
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
                new_case(g, NULL);
            else if(key == CK_B)
                to_menu(g);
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
    // If a frame ran late, catch up a little but never leap ahead.
    while(ms - g->last_frame >= FRAME_MS && steps < 3)
    {
        g->last_frame += FRAME_MS;
        g->frames++;
        steps++;
        if(g->roll_t && ++g->roll_t > ROLL)
            g->roll_t = 0;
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
    if(ms - g->last_frame >= FRAME_MS) // drop the rest of a backlog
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

// How far a rolling value has moved, out of 16, for each roll frame.
static const uint8_t ease[ROLL + 1] = {0, 3, 8, 13, 16};

// A small padlock beside anything that isn't ready yet.
static void padlock(uint8_t* fb, int x, int y, unsigned level, int y0, int y1)
{
    static const uint8_t rows[7] = {0x0E, 0x11, 0x11, 0x1F, 0x1B, 0x1F, 0x1F};
    for(int r = 0; r < 7; r++)
        for(int c = 0; c < 5; c++)
            if(rows[r] >> (4 - c) & 1u && y + r >= y0 && y + r < y1 &&
               gfx_dither(x + c, y + r, level))
                gfx_pixel(fb, x + c, y + r, true);
}

static bool note_on(const ClGame* g)
{
    return g->note && (int32_t)(g->note_until - g->now) > 0;
}

static void draw_custom(ClGame* g)
{
    uint8_t* fb = g->fb;
    gfx_text(fb, 0, 0, "$ start --custom");
    if(blink_on(g))
        cursor(fb, 17, 0);
    for(unsigned i = 0; i <= CATEGORIES; i++)
    {
        int y = 8 + (int)i * 8;
        if(i == g->cust_row)
            gfx_text(fb, 0, y, ">");
        if(i == CATEGORIES)
        {
            gfx_text(fb, 6, y, "Start");
            continue;
        }
        // A small tick box (or a padlock) keeps room for long names.
        if(cat_locked(i))
            padlock(fb, 6, y, 16, 0, CL_H);
        else
        {
            gfx_fill(fb, 6, y + 1, 5, 1, 1);
            gfx_fill(fb, 6, y + 5, 5, 1, 1);
            gfx_fill(fb, 6, y + 1, 1, 5, 1);
            gfx_fill(fb, 10, y + 1, 1, 5, 1);
            if(g->cust_mask >> i & 1u)
                gfx_fill(fb, 7, y + 2, 3, 3, 1);
        }
        gfx_text(fb, 13, y, categories[i]);
    }
    gfx_text(fb, 0, 56, note_on(g) ? g->note : "A: Toggle  B: Back");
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

// The choices around a prompt's highlighted part, like a reel: the ones
// before and after sit above and below it. While rolling, the reel slides
// one place, words thinning out as they leave and filling in as they come.
// When not rolling the caller has drawn the part inverted; when rolling it
// has left the part out and filled its bar white.
static void reel(uint8_t* fb, int sx, int bw, const char* const* l, unsigned n,
                 unsigned cur, bool rolling, unsigned old, int dir, unsigned t)
{
    if(n < 2)
        return;
    if(!rolling)
    {
        const char* prev = l[(cur + n - 1) % n];
        const char* next = l[(cur + 1) % n];
        if(n > 2 || cur == 1)
            gfx_text(fb, sx, 40, *prev ? prev : "_");
        if(n > 2 || cur == 0)
            gfx_text(fb, sx, 56, *next ? next : "_");
        return;
    }
    int d = (int)(8 * ease[t] / 16);
    for(int j = -2; j <= 2; j++)
    {
        if(n == 2 && j != 0 && j != dir)
            continue; // two choices: just the pair, no repeats
        int pos = j * 8 - dir * d, apos = pos < 0 ? -pos : pos;
        if(apos >= 16)
            continue;
        const char* w = l[(unsigned)((int)old + (int)n * 4 + j) % n];
        if(!*w)
            w = "_";
        unsigned lev = apos <= 8 ? 16u : (unsigned)(16 - apos) * 2u;
        int y = 48 + pos;
        gfx_text_fx(fb, sx, y, w, lev, false, 0, CL_W, 40, 48, true);
        gfx_text_fx(fb, sx, y, w, 16, false, sx - 1, sx - 1 + bw, 48, 56, false);
        gfx_text_fx(fb, sx, y, w, lev, false, 0, CL_W, 56, 64, true);
    }
}

static void draw_term(ClGame* g)
{
    uint8_t* fb = g->fb;
    bool idle   = !typing(g) && g->after == AFTER_NONE && g->screen == SCR_TERM;
    // History plus the line being typed, scrolled back if B+Up was used.
    unsigned total, rows = term_rows(g, &total);
    unsigned first = total > rows ? total - rows : 0;
    unsigned back  = g->scroll < first ? g->scroll : first;
    first -= back;
    for(unsigned i = first, row = 0; i < total && row < rows; i++, row++)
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
    if(back)
    {
        // A thin bar on the right edge shows where the view sits.
        int h   = (int)(rows * 8) - 1;
        int len = h * (int)rows / (int)total;
        if(len < 3)
            len = 3;
        int top = (h - len) * (int)first / (int)(total - rows);
        gfx_fill(fb, CL_W - 2, 0, 1, h, 0);
        gfx_fill(fb, CL_W - 1, 0, 1, h, 0);
        gfx_fill(fb, CL_W - 1, top, 1, len, 1);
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
    // A line between the story above and the command area below.
    gfx_fill(fb, 0, 39, CL_W, 1, 1);
    Prompt p;
    build_prompt(g, &p);
    unsigned len = (unsigned)strlen(p.text);
    unsigned end = p.start[g->slot] + p.len[g->slot];
    unsigned off = end + 1 > CL_COLS ? end + 1 - CL_COLS : 0;
    if(off > p.start[g->slot])
        off = p.start[g->slot];
    const char* l[MAX_OPTIONS];
    unsigned n = cl_options(&g->world, &g->play, g->sel, g->slot, l, MAX_OPTIONS);
    if(n > MAX_OPTIONS)
        n = MAX_OPTIONS;
    bool rolling = g->roll_t && g->roll_what == 2 && n > 1;
    unsigned s0 = p.start[g->slot], s1 = s0 + p.len[g->slot];
    for(unsigned c = off; c < len && c - off < CL_COLS; c++)
        if(!rolling || c < s0 || c >= s1)
            gfx_char(fb, (int)(c - off) * 6, 48, p.text[c], true);
    // The chosen slot is inverted.
    int sx = (int)(s0 - off) * 6, bw = p.len[g->slot] * 6 + 1;
    gfx_fill(fb, sx - 1, 48, bw, 8, rolling ? 1 : 2);
    if(len - off < CL_COLS && blink_on(g))
        cursor(fb, (int)(len - off) + 1, 6);
    reel(fb, sx, bw, l, n, g->sel[g->slot], rolling, g->roll_old, g->roll_dir, g->roll_t);
    if(rolling)
        return;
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

// The ./ menu. Above the line, what the highlighted part means; below it,
// the pretend command with the part on a reel, as in the game.
static void draw_menu(ClGame* g)
{
    uint8_t* fb = g->fb;
    char head[32];
    const char* about;
    bool locked = false;
    if(g->field == 0)
    {
        cl_copy(head, sizeof head, firsts[g->first]);
        if(g->first < LEVELS)
        {
            cl_cat(head, sizeof head, ": ");
            cl_cat(head, sizeof head, cl_level_name(g->first));
        }
        about = first_about[g->first];
    }
    else
    {
        cl_copy(head, sizeof head, pick_keys[g->pick]);
        cl_cat(head, sizeof head,
               strlen(picks[g->pick]) + 3 > CL_COLS ? ":" : ": ");
        cl_cat(head, sizeof head, picks[g->pick]);
        about  = pick_about[g->pick];
        locked = pick_locked(g->pick);
    }
    gfx_text(fb, 0, 2, head);
    gfx_text(fb, 0, 14, about);
    // The padlock goes after the name, or after the line below when a
    // long name fills the row.
    if(locked && strlen(head) * 6 + 8 <= CL_W)
        padlock(fb, (int)strlen(head) * 6 + 3, 2, 16, 0, CL_H);
    else if(locked)
        padlock(fb, (int)strlen(about) * 6 + 3, 14, 16, 0, CL_H);
    if(g->quit_ask)
        gfx_text(fb, 0, 26, "Leave? A: Yes  B: No");
    else if(note_on(g))
        gfx_text(fb, 0, 26, g->note);
    gfx_fill(fb, 0, 39, CL_W, 1, 1);
    // $ ./first-key
    const char* part[2] = {firsts[g->first], pick_keys[g->pick]};
    unsigned parts      = g->first < LEVELS ? 2 : 1;
    int x               = 0;
    gfx_text(fb, x, 48, "$ ./");
    x += 4 * 6;
    int sx = 0, bw = 0;
    for(unsigned i = 0; i < parts; i++)
    {
        if(i)
        {
            gfx_text(fb, x, 48, "-");
            x += 6;
        }
        bool active  = i == g->field;
        bool rolling = active && g->roll_t && g->roll_what == i;
        if(active)
        {
            sx = x;
            bw = (int)strlen(part[i]) * 6 + 1;
        }
        if(!rolling)
            gfx_text(fb, x, 48, part[i]);
        x += (int)strlen(part[i]) * 6;
    }
    bool rolling = g->roll_t && g->roll_what == g->field;
    gfx_fill(fb, sx - 1, 48, bw, 8, rolling ? 1 : 2);
    if(g->field == 0)
        reel(fb, sx, bw, firsts, FIRSTS, g->first, rolling, g->roll_old, g->roll_dir,
             g->roll_t);
    else
        reel(fb, sx, bw, pick_keys, PICKS, g->pick, rolling, g->roll_old, g->roll_dir,
             g->roll_t);
    if(blink_on(g))
        gfx_fill(fb, x + 6, 48, 5, 7, 1);
}

// ./settings: four rows and Back.
static void draw_settings(ClGame* g)
{
    uint8_t* fb = g->fb;
    gfx_text(fb, 0, 0, "$ ./settings");
    if(blink_on(g))
        cursor(fb, 13, 0);
    static const char* const names[SET_ROWS] = {"Sound", "Volume", "Lights", "Brightness",
                                                "Back"};
    const ClSettings* s = &g->set;
    for(unsigned r = 0; r < SET_ROWS; r++)
    {
        int y = 10 + (int)r * 9;
        if(r == g->set_row)
            gfx_text(fb, 0, y, ">");
        gfx_text(fb, 6, y, names[r]);
        if(r == SET_SOUND || r == SET_LIGHTS)
            gfx_text(fb, 84, y, (r == SET_SOUND ? s->sound : s->lights) ? "On" : "Off");
        else if(r == SET_VOLUME || r == SET_BRIGHT)
        {
            unsigned v = r == SET_VOLUME ? s->volume : s->bright;
            for(unsigned b = 0; b < 5; b++)
            {
                int bx = 84 + (int)b * 7;
                gfx_fill(fb, bx, y + 1, 5, 6, 1);
                if(b >= v)
                    gfx_fill(fb, bx + 1, y + 2, 3, 4, 0);
            }
        }
    }
    gfx_fill(fb, 0, 55, CL_W, 1, 1);
    gfx_text(fb, 0, 57, "<>: Change  B: Back");
}

static void draw_help(ClGame* g)
{
    uint8_t* fb = g->fb;
    static const char* const names[CMDS] = {
        "ls",   "cd",        "cat", "pwd",      "ssh", "exit", "grep",
        "strings", "exiftool", "unzip", "echo", "base64", "git", "curl",
        "nc",   "sudo",      "gcc", "./",       "wget", "nmap", "searchsploit",
        "file", "xxd",       "binwalk", "tshark", "fls", "icat"};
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
        case SCR_MENU:
            draw_menu(g);
            break;
        case SCR_CUSTOM:
            draw_custom(g);
            break;
        case SCR_SETTINGS:
            draw_settings(g);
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
