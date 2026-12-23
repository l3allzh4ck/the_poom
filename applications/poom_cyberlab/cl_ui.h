// SPDX-License-Identifier: MIT
// Screens, typing effect and the falling-character rain.
#pragma once
#include "cl.h"

enum
{
    CATEGORIES = 4,
    PICKS      = CATEGORIES + 2, // Mixed, the categories, Custom
    RAIN_COLS  = 32,
    RAIN_ROWS  = 11,
    LANDERS    = 170,
    QUEUE      = 40
};

typedef enum
{
    SCR_INTRO,
    SCR_MENU,
    SCR_CUSTOM,
    SCR_SETTINGS,
    SCR_TERM,
    SCR_HELP,
    SCR_RAIN,
    SCR_WIN
} ClScreen;

typedef struct
{
    int8_t head;
    uint8_t speed, len, peak, t;
    bool live;
    char cell[RAIN_ROWS];
} ClDrop;

typedef struct
{
    uint8_t x, row, start, len, origin; // origin: first row a trail may use
    int8_t head;
    char ch, cell[RAIN_ROWS];
    bool landed, art; // art: paints a 4x6 patch of the rabbit
} ClLander;

typedef struct
{
    ClDrop drop[RAIN_COLS];
    ClLander land[LANDERS];
    uint8_t nland, invert_at, done_at;
    uint16_t frame;
    bool draining, win;
    bool banner;      // row 2 is the full-width New Command bar
    uint8_t bars;     // rows (bit per row) that sit on a white bar once landed
    uint16_t bar_from[8]; // frame each bar row finished landing (0: not yet)
    uint8_t bar_x0;   // left edge of the text bars, in pixels
    ClLine row[8]; // banner on row 2, info row 4, contact rows 6-7
} ClRain;

// Sounds and light effects the game asks for; the device glue plays them.
enum
{
    SFX_KEY    = 1u << 0, // a value or part moved
    SFX_RUN    = 1u << 1, // a command ran
    SFX_UNLOCK = 1u << 2, // New Command
    SFX_WIN    = 1u << 3, // Case Complete
    SFX_ERROR  = 1u << 4, // something can't be picked
    SFX_PAW    = 1u << 5, // the paw print flashed
    SFX_TITLE  = 1u << 6, // the title appeared in the opening
    SFX_TYPE   = 1u << 7  // a letter typed in the opening
};

typedef struct
{
    bool sound, lights;
    uint8_t volume, bright; // 1..5
} ClSettings;

typedef struct
{
    ClWorld world;
    ClPlay play;
    uint32_t rng;
    uint8_t screen, back_screen;
    // ./ menu: field 0 is the first part (alpha..delta, settings, exit),
    // field 1 the category number; pick indexes Mixed..Custom
    uint8_t field, first, level, pick, cust_row, cust_mask, set_row;
    ClSettings set;
    bool set_dirty; // settings changed since the glue last saved them
    uint16_t sfx;   // SFX_* waiting to be played
    const char* note; // short message on the bottom row of a menu
    uint32_t note_until;
    // slot-machine roll of a changed value: what 0/1 menu field, 2 command slot
    uint8_t roll_t, roll_what, roll_old;
    int8_t roll_dir;
    // terminal
    ClLine hist[HIST];
    uint8_t nhist;
    ClLine queue[QUEUE];
    uint8_t nqueue, qline, qchar, page;
    bool paused, quit_ask;
    uint8_t scroll; // history rows scrolled up from the bottom
    uint8_t after; // what follows the typing: nothing, rain or win
    uint8_t sel[MAX_SLOTS], slot, help_cmd;
    uint32_t now, last_frame, blink_from, frames;
    ClRain rain;
    uint8_t wait;
    uint16_t intro;   // intro frame count
    uint16_t wipe_done;           // intro frame the rain finished wiping
    uint8_t reveal[RAIN_COLS];    // how far down the rain has wiped each column
    uint32_t paw_from; // when the paw print started flashing
    bool paw_pending;
    uint8_t fb[CL_FB];
} ClGame;

void cl_game_init(ClGame* g, uint32_t seed);
bool cl_game_key(ClGame* g, ClKey key); // false: leave CyberLab
void cl_game_tick(ClGame* g, uint32_t ms);
void cl_game_draw(ClGame* g);           // renders into g->fb
bool cl_game_busy(const ClGame* g);     // typing or animating
bool cl_game_cursor_lit(const ClGame* g); // the opening's cursor is showing
uint16_t cl_game_take_sfx(ClGame* g);   // SFX_* asked for since the last call

// Drawing on a page-layout 1-bit buffer (cl_gfx.c)
void gfx_clear(uint8_t* fb);
void gfx_pixel(uint8_t* fb, int x, int y, bool on);
void gfx_fill(uint8_t* fb, int x, int y, int w, int h, int mode); // 0,1,2=invert
void gfx_char(uint8_t* fb, int x, int y, char c, bool on);
void gfx_text(uint8_t* fb, int x, int y, const char* s);
bool gfx_glyph(char c, int col, int row); // is this font pixel set?
bool gfx_dither(int x, int y, unsigned level); // 0..16
// Text with a dither level (16 = solid), optional grey checker, clipped to
// x0 <= x < x1 and y0 <= y < y1, drawn white (on) or black.
void gfx_text_fx(uint8_t* fb, int x, int y, const char* s, unsigned level,
                 bool grey, int x0, int x1, int y0, int y1, bool on);
void gfx_tiny(uint8_t* fb, int x, int y, char c, unsigned level);
char gfx_tiny_random(uint32_t* rng);
