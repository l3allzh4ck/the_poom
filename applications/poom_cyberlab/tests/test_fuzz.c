// SPDX-License-Identifier: MIT
// Mashes random buttons through many cases, under the sanitizers, and
// checks the game never breaks its own rules.
#include "../cl_ui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static ClGame g;

int main(int argc, char** argv)
{
    unsigned runs = argc > 1 ? (unsigned)atoi(argv[1]) : 200;
    uint32_t r = 12345, ms = 1000;
    unsigned wins = 0, rains = 0, cases = 0, customs = 0;
    for(unsigned run = 0; run < runs; run++)
    {
        cl_game_init(&g, run * 2654435761u + 1);
        for(unsigned step = 0; step < 6000; step++)
        {
            unsigned roll = cl_rand(&r) % 100;
            // Lean on A and Down so cases actually move along.
            ClKey key = roll < 30 ? CK_A
                        : roll < 52 ? CK_DOWN
                        : roll < 61 ? CK_UP
                        : roll < 72 ? CK_RIGHT
                        : roll < 82 ? CK_LEFT
                        : roll < 91 ? CK_B
                        : roll < 94 ? CK_SCROLL_UP
                        : roll < 97 ? CK_SCROLL_DOWN
                                    : CK_HOLD_A;
            if(!cl_game_key(&g, key))
            {
                cl_game_init(&g, cl_rand(&r));
                continue;
            }
            unsigned ticks = 1 + cl_rand(&r) % 6;
            for(unsigned t = 0; t < ticks; t++)
            {
                ms += 50;
                cl_game_tick(&g, ms);
            }
            cl_game_draw(&g);
            assert(g.screen <= SCR_WIN);
            assert(g.nhist <= HIST);
            assert(g.nqueue <= QUEUE);
            assert(g.field < 2 && g.level < LEVELS && g.pick < PICKS && g.first < LEVELS + 2);
            assert(g.set_row < 5 && g.set.volume >= 1 && g.set.volume <= 5);
            assert(g.cust_row <= CATEGORIES && g.roll_t <= 5);
            assert(g.scroll <= HIST);
            if(g.screen == SCR_CUSTOM)
                customs++;
            if(g.screen == SCR_TERM && !cl_game_busy(&g))
                assert(g.slot < cl_slots(&g.world, &g.play, g.sel));
            if(g.screen == SCR_RAIN)
                rains++;
            if(g.screen == SCR_WIN)
            {
                wins++;
                cl_game_key(&g, CK_A); // next case
            }
            if(g.screen == SCR_TERM && g.play.commands == 0)
                cases++;
        }
    }
    printf("fuzz: %u runs ok (%u rain frames, %u custom-screen frames, %u wins by luck)\n",
           runs, rains, customs, wins);
    return 0;
}
