// SPDX-License-Identifier: MIT
#include "cl_ui.h"

extern const uint8_t poom_arduboy_font5x7[];

void gfx_clear(uint8_t* fb)
{
    for(unsigned i = 0; i < CL_FB; i++)
        fb[i] = 0;
}

void gfx_pixel(uint8_t* fb, int x, int y, bool on)
{
    if(x < 0 || y < 0 || x >= CL_W || y >= CL_H)
        return;
    uint8_t* b = &fb[(y >> 3) * CL_W + x];
    uint8_t bit = (uint8_t)(1u << (y & 7));
    if(on)
        *b |= bit;
    else
        *b &= (uint8_t)~bit;
}

void gfx_fill(uint8_t* fb, int x, int y, int w, int h, int mode)
{
    for(int j = y; j < y + h; j++)
        for(int i = x; i < x + w; i++)
        {
            if(i < 0 || j < 0 || i >= CL_W || j >= CL_H)
                continue;
            uint8_t* b  = &fb[(j >> 3) * CL_W + i];
            uint8_t bit = (uint8_t)(1u << (j & 7));
            if(mode == 2)
                *b ^= bit;
            else if(mode)
                *b |= bit;
            else
                *b &= (uint8_t)~bit;
        }
}

void gfx_char(uint8_t* fb, int x, int y, char c, bool on)
{
    if(c < 0x20 || c > 0x7E)
        c = '?';
    const uint8_t* g = &poom_arduboy_font5x7[(unsigned)(c - 0x20) * 5u];
    for(int col = 0; col < 5; col++)
        for(int row = 0; row < 7; row++)
            if(g[col] >> row & 1u)
                gfx_pixel(fb, x + col, y + row, on);
}

void gfx_text(uint8_t* fb, int x, int y, const char* s)
{
    for(; *s; s++, x += 6)
        gfx_char(fb, x, y, *s, true);
}

bool gfx_glyph(char c, int col, int row)
{
    if(c < 0x20 || c > 0x7E)
        c = '?';
    if(col < 0 || col > 4 || row < 0 || row > 6)
        return false;
    return poom_arduboy_font5x7[(unsigned)(c - 0x20) * 5u + (unsigned)col] >> row & 1u;
}

// An original 3x5 glyph set for the rain. Each glyph is five rows of
// three bits, top row first, high bit on the left.
static const struct
{
    char c;
    uint16_t bits;
} tiny[] = {
#define G(c, a, b, d, e, f) {c, (uint16_t)((a << 12) | (b << 9) | (d << 6) | (e << 3) | f)}
    G('0', 7, 5, 5, 5, 7), G('1', 2, 6, 2, 2, 7), G('2', 6, 1, 2, 4, 7),
    G('3', 6, 1, 2, 1, 6), G('4', 5, 5, 7, 1, 1), G('5', 7, 4, 6, 1, 6),
    G('6', 3, 4, 7, 5, 7), G('7', 7, 1, 2, 2, 2), G('8', 7, 5, 7, 5, 7),
    G('9', 7, 5, 7, 1, 6), G('A', 2, 5, 7, 5, 5), G('C', 3, 4, 4, 4, 3),
    G('E', 7, 4, 6, 4, 7), G('F', 7, 4, 6, 4, 4), G('H', 5, 5, 7, 5, 5),
    G('K', 5, 6, 4, 6, 5), G('L', 4, 4, 4, 4, 7), G('N', 6, 5, 5, 5, 5),
    G('P', 6, 5, 6, 4, 4), G('R', 6, 5, 6, 5, 5), G('T', 7, 2, 2, 2, 2),
    G('X', 5, 5, 2, 5, 5), G('Z', 7, 1, 2, 4, 7), G('+', 0, 2, 7, 2, 0),
    G('=', 0, 7, 0, 7, 0), G('/', 1, 1, 2, 4, 4), G('*', 5, 2, 7, 2, 5),
    G('<', 1, 2, 4, 2, 1), G('>', 4, 2, 1, 2, 4), G(':', 0, 2, 0, 2, 0),
    G('#', 5, 7, 5, 7, 5), G('%', 5, 1, 2, 4, 5), G('?', 6, 1, 2, 0, 2),
    G('-', 0, 0, 7, 0, 0), G('|', 2, 2, 2, 2, 2),
#undef G
};
enum
{
    TINY = sizeof tiny / sizeof tiny[0]
};

// 4x4 ordered dither: a pixel shows when its threshold is below level.
static const uint8_t bayer[4][4] = {
    {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

bool gfx_dither(int x, int y, unsigned level)
{
    return bayer[y & 3][x & 3] < level;
}

void gfx_text_fx(uint8_t* fb, int x, int y, const char* s, unsigned level,
                 bool grey, int x0, int x1, int y0, int y1, bool on)
{
    for(; *s; s++, x += 6)
        for(int col = 0; col < 5; col++)
            for(int row = 0; row < 7; row++)
            {
                int px = x + col, py = y + row;
                if(px < x0 || px >= x1 || py < y0 || py >= y1 || px < 0 || py < 0)
                    continue;
                if(!gfx_glyph(*s, col, row) || (grey && !gfx_dither(px, py, 12)))
                    continue;
                if(gfx_dither(px, py, level))
                    gfx_pixel(fb, px, py, on);
            }
}

void gfx_tiny(uint8_t* fb, int x, int y, char c, unsigned level)
{
    uint16_t bits = 0;
    for(unsigned i = 0; i < TINY; i++)
        if(tiny[i].c == c)
            bits = tiny[i].bits;
    for(int r = 0; r < 5; r++)
        for(int col = 0; col < 3; col++)
            if(bits >> (14 - (r * 3 + col)) & 1u)
            {
                int px = x + col, py = y + r;
                if(px >= 0 && py >= 0 && bayer[py & 3][px & 3] < level)
                    gfx_pixel(fb, px, py, true);
            }
}

char gfx_tiny_random(uint32_t* rng)
{
    return tiny[cl_rand(rng) % TINY].c;
}
