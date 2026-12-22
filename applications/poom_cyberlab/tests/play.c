// SPDX-License-Identifier: MIT
// Host preview: type one key per line and see the 128x64 screen as text.
// w/s up/down, a/d left/right, x = A, h = hold A, b = B, q quits.
#include "../cl_ui.h"
#include <stdio.h>
#include <stdlib.h>

static ClGame g;
static uint32_t ms = 1000;

static void show(void)
{
    cl_game_draw(&g);
    for(int y = 0; y < CL_H; y += 2)
    {
        for(int x = 0; x < CL_W; x++)
        {
            int top = g.fb[(y >> 3) * CL_W + x] >> (y & 7) & 1;
            int bot = g.fb[((y + 1) >> 3) * CL_W + x] >> ((y + 1) & 7) & 1;
            fputs(top && bot ? "\xe2\x96\x88" : top ? "\xe2\x96\x80" : bot ? "\xe2\x96\x84" : " ", stdout);
        }
        putchar('\n');
    }
    puts("----");
}

int main(int argc, char** argv)
{
    cl_game_init(&g, argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 0) : 1);
    char line[16];
    show();
    while(fgets(line, sizeof line, stdin))
    {
        ClKey k;
        switch(line[0])
        {
            case 'w': k = CK_UP; break;
            case 's': k = CK_DOWN; break;
            case 'a': k = CK_LEFT; break;
            case 'd': k = CK_RIGHT; break;
            case 'x': k = CK_A; break;
            case 'h': k = CK_HOLD_A; break;
            case 'b': k = CK_B; break;
            case 'q': return 0;
            default: continue;
        }
        if(!cl_game_key(&g, k))
            return 0;
        // Let typing and rain run until the screen waits for you.
        for(unsigned i = 0; i < 400 && cl_game_busy(&g) && !g.paused; i++)
        {
            ms += 50;
            cl_game_tick(&g, ms);
        }
        ms += 50;
        cl_game_tick(&g, ms);
        show();
    }
    return 0;
}
