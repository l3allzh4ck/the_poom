// SPDX-License-Identifier: MIT
// Screens, typing effect and the falling-character rain.
#pragma once
#include "cl.h"

enum
{
    CATEGORIES = 5,
    RAIN_COLS  = 32,
    RAIN_ROWS  = 11,
    LANDERS    = 170,
    QUEUE      = 40
};

typedef enum
{
    SCR_INTRO,
    SCR_HOME,
    SCR_LEVEL,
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
    uint8_t nland, frame, invert_at, done_at;
    bool draining, win, intro;
    ClLine row[8]; // banner on row 2, info row 4, contact rows 6-7
} ClRain;

typedef struct
{
    ClWorld world;
    ClPlay play;
    uint32_t rng;
    uint8_t screen, back_screen, menu, category, level;
    // terminal
    ClLine hist[HIST];
    uint8_t nhist;
    ClLine queue[QUEUE];
    uint8_t nqueue, qline, qchar, page;
    bool paused, quit_ask;
    uint8_t after; // what follows the typing: nothing, rain or win
    uint8_t sel[MAX_SLOTS], slot, help_cmd;
    uint32_t now, last_frame, blink_from, frames;
    ClRain rain;
    uint8_t wait;
    uint16_t intro;   // intro frame count
    uint32_t paw_from; // when the paw print started flashing
    bool paw_pending;
    uint8_t fb[CL_FB];
} ClGame;

void cl_game_init(ClGame* g, uint32_t seed);
bool cl_game_key(ClGame* g, ClKey key); // false: leave CyberLab
void cl_game_tick(ClGame* g, uint32_t ms);
void cl_game_draw(ClGame* g);           // renders into g->fb
bool cl_game_busy(const ClGame* g);     // typing or animating

// Drawing on a page-layout 1-bit buffer (cl_gfx.c)
void gfx_clear(uint8_t* fb);
void gfx_pixel(uint8_t* fb, int x, int y, bool on);
void gfx_fill(uint8_t* fb, int x, int y, int w, int h, int mode); // 0,1,2=invert
void gfx_char(uint8_t* fb, int x, int y, char c, bool on);
void gfx_text(uint8_t* fb, int x, int y, const char* s);
void gfx_tiny(uint8_t* fb, int x, int y, char c, unsigned level);
char gfx_tiny_random(uint32_t* rng);
