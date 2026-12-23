// SPDX-License-Identifier: MIT
// Solves thousands of generated cases per level with the walkthrough bot.
// Pass LEVEL SEED to print one solve step by step.
#include "walk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char** argv)
{
    static ClWorld w;
    if(argc > 2)
    {
        static Walker k;
        k.w = &w;
        k.verbose = true;
        k.use_paths = argc > 3;
        cl_generate_in(&w, argc > 4 ? (unsigned)atoi(argv[4]) : CAT_GENERAL,
                       (unsigned)atoi(argv[1]), (uint32_t)strtoul(argv[2], 0, 10));
        cl_begin(&w, &k.p);
        printf("level %d target %d steps:", w.level, w.target_kind);
        for(unsigned i = 0; i < w.nsteps; i++) printf(" %d", w.step[i].kind);
        printf("\n");
        bool ok = walk_solve(&k);
        printf("%s in %u\n", ok ? "WON" : "FAILED", k.steps);
        return !ok;
    }
    unsigned fails = 0;
    for(unsigned cat = 0; cat < CAT_BUILT; cat++)
    for(unsigned lv = 0; lv < LEVELS; lv++)
    {
        unsigned bad = 0, total = 0;
        for(uint32_t s = 1; s <= 3000; s++)
        {
            static Walker k;
            memset(&k, 0, sizeof k);
            k.w = &w;
            k.use_paths = s & 1;
            cl_generate_in(&w, cat, lv, s * 2654435761u);
            cl_begin(&w, &k.p);
            if(!walk_solve(&k)) { if(bad < 3) printf("fail lv %u seed %u\n", lv, s * 2654435761u); bad++; }
            total += k.steps;
        }
        printf("%s level %u: %u failed, avg %u cmds\n", cat ? "forensics" : "general  ", lv, bad, total / 3000);
        fails += bad;
    }
    return fails != 0;
}
