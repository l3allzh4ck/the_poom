// SPDX-License-Identifier: MIT
// Plays whole cases through the button handler, as a player would.
#include "../cl_ui.h"
#include "walk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ClGame g;
static ClWorld copy;
static Walker k;
static uint32_t clock_ms = 1000;
static FILE* dump;
static unsigned frames;

static void frame(void)
{
    clock_ms += 50;
    cl_game_tick(&g, clock_ms);
    cl_game_draw(&g);
    if(dump)
    {
        fwrite(g.fb, 1, CL_FB, dump);
        frames++;
    }
}

static void settle(void)
{
    for(unsigned i = 0; i < 4000; i++)
    {
        if(g.paused)
        {
            cl_game_key(&g, CK_A);
            frame();
            continue;
        }
        if(g.screen == SCR_RAIN)
        {
            frame();
            if(g.rain.frame > g.rain.done_at + 2)
                cl_game_key(&g, CK_A);
            continue;
        }
        if(!cl_game_busy(&g) && g.screen != SCR_WIN)
            return;
        if(g.screen == SCR_WIN && !cl_game_busy(&g))
            return;
        frame();
    }
    fprintf(stderr, "never settled on screen %u\n", g.screen);
    exit(1);
}

static void press(ClKey key)
{
    if(!cl_game_key(&g, key))
    {
        fprintf(stderr, "game exited\n");
        exit(1);
    }
    frame();
}

static const char* label_at(unsigned slot)
{
    static const char* l[MAX_OPTIONS];
    unsigned n = cl_options(&g.world, &g.play, g.sel, slot, l, MAX_OPTIONS);
    return g.sel[slot] < n ? l[g.sel[slot]] : NULL;
}

static bool choose(unsigned slot, const char* want)
{
    if(slot >= cl_slots(&g.world, &g.play, g.sel) && !want[0])
        return true;
    while(g.slot > slot)
        press(CK_LEFT);
    while(g.slot < slot)
    {
        unsigned before = g.slot;
        press(CK_RIGHT);
        if(g.slot == before)
            return false;
    }
    for(unsigned i = 0; i < MAX_OPTIONS + 1; i++)
    {
        const char* l = label_at(slot);
        if(l && !strcmp(l, want))
            return true;
        press(CK_DOWN);
    }
    return false;
}

int main(int argc, char** argv)
{
    unsigned seeds = argc > 1 ? (unsigned)atoi(argv[1]) : 200;
    if(argc > 2)
        dump = fopen(argv[2], "wb");
    unsigned bad = 0, played[CAT_BUILT] = {0};
    // Menu rules: a locked category doesn't start, Custom needs a tick,
    // B goes back from Custom, and B then B on the menu stays put.
    cl_game_init(&g, 99);
    press(CK_A);
    press(CK_RIGHT);
    press(CK_DOWN);
    press(CK_DOWN); // Cryptography, locked
    press(CK_A);
    if(g.screen != SCR_MENU || !g.note)
    {
        printf("menu: locked category started\n");
        bad++;
    }
    while(g.pick != PICKS - 1)
        press(CK_DOWN);
    press(CK_A); // Custom
    press(CK_A); // untick General Skills
    press(CK_UP);
    press(CK_A); // Start with nothing ticked
    if(g.screen != SCR_CUSTOM)
    {
        printf("custom: started with nothing ticked\n");
        bad++;
    }
    press(CK_B);
    press(CK_B);
    press(CK_B);
    if(g.screen != SCR_MENU)
    {
        printf("menu: back/leave handling wrong\n");
        bad++;
    }
    // ./settings: change the volume, then back to the menu.
    press(CK_LEFT);
    while(g.first != LEVELS)
        press(CK_UP);
    press(CK_RIGHT); // no category part for settings
    press(CK_A);
    press(CK_DOWN);
    press(CK_RIGHT);
    if(g.screen != SCR_SETTINGS || g.field != 0 || g.set.volume != 4 || !g.set_dirty)
    {
        printf("settings: volume didn't change\n");
        bad++;
    }
    press(CK_B);
    if(g.screen != SCR_MENU)
    {
        printf("settings: B didn't go back\n");
        bad++;
    }
    for(unsigned level = 0; level < LEVELS; level++)
        for(unsigned s = 1; s <= seeds; s++)
        {
            cl_game_init(&g, s * 7919u + level);
            if(s % 3 == 0) // sometimes watch the whole intro
                for(unsigned i = 0; i < 900 && g.screen == SCR_INTRO; i++)
                    frame();
            else
                press(CK_A); // skip the intro
            if(g.screen != SCR_MENU)
            {
                printf("intro didn't reach the menu\n");
                bad++;
                continue;
            }
            // Roll the difficulty to this level (the menu keeps the last pick).
            press(CK_LEFT);
            while(g.first != level)
                press(CK_DOWN);
            press(CK_RIGHT);
            if(s % 4 == 0)
            {
                // Custom: roll back from Mixed, open the checklist, then Start.
                while(g.pick != PICKS - 1)
                    press(CK_UP);
                press(CK_A);
                if(g.screen != SCR_CUSTOM)
                {
                    printf("custom didn't open\n");
                    bad++;
                    continue;
                }
                press(CK_UP); // wraps to Start
                press(CK_A);
            }
            else
            {
                // Mixed, General Skills or Forensics in turn.
                unsigned want = s % 4 == 2 ? 3u : s % 4 == 1 ? 0u : 1u;
                while(g.pick != want)
                    press(CK_DOWN);
                press(CK_A); // start the case
            }
            settle();
            if(g.screen != SCR_TERM)
            {
                printf("level %u seed %u: case didn't start\n", level, s);
                bad++;
                continue;
            }
            if(s == 1)
            {
                // B+Up scrolls back through the brief; an arrow jumps back.
                uint8_t was = g.sel[0];
                press(CK_SCROLL_UP);
                bool up = g.scroll == 1;
                press(CK_DOWN);
                if(!up || g.scroll || g.sel[0] != was)
                {
                    printf("level %u: scrollback didn't work\n", level);
                    bad++;
                }
            }
            played[g.world.category < CAT_BUILT ? g.world.category : 0]++;
            copy = g.world;
            memset(&k, 0, sizeof k);
            k.w = &copy;
            cl_begin(&copy, &k.p);
            if(!walk_solve(&k))
            {
                printf("walk failed level %u seed %u\n", level, s);
                bad++;
                continue;
            }
            bool ok = true;
            for(unsigned c = 0; c < k.nrec && ok; c++)
            {
                for(unsigned slot = 0; slot < 4 && ok; slot++)
                {
                    if(k.rec[c][slot][0] == 1)
                        break;
                    if(!choose(slot, k.rec[c][slot]))
                    {
                        printf("level %u seed %u: can't pick '%s' (slot %u, cmd %u)\n",
                               level, s, k.rec[c][slot], slot, c);
                        ok = false;
                    }
                }
                if(!ok)
                    break;
                press(CK_A);
                settle();
            }
            settle();
            if(!ok || !g.play.won || g.screen != SCR_WIN)
            {
                if(ok)
                    printf("level %u seed %u: not won (screen %u)\n", level, s, g.screen);
                bad++;
                continue;
            }
            // From the win screen, B goes back to the menu.
            press(CK_B);
            if(g.screen != SCR_MENU)
            {
                printf("win: B didn't go home\n");
                bad++;
            }
            if(dump && frames > 6000)
            {
                fclose(dump);
                dump = NULL;
            }
        }
    printf("%u of %u cases failed through the buttons (%u General Skills, %u Forensics)\n",
           bad, seeds * LEVELS, played[CAT_GENERAL], played[CAT_FORENSICS]);
    return bad != 0;
}
