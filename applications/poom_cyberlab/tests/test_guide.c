// SPDX-License-Identifier: MIT
#include "../level_art.h"
#include "../notebook.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void tap(Notebook* u, Key k)
{
    assert(press(u, k));
    render(u);
}

int main(void)
{
    Notebook levels = {.page = LEVEL};
    assert(sizeof level_art[0] == 40 * 48 / 8);
    for(unsigned i = 0; i < 4; i++)
    {
        render(&levels);
        assert(levels.row == i && levels.lines[2 + i][0] == '>');
        for(unsigned j = 2; j <= 5; j++)
        {
            assert(strlen(levels.lines[j]) * 6 <= 86);
            assert(levels.lines[j][0]);
        }
        assert(
            memcmp(level_art[i], level_art[(i + 1) % 4], sizeof level_art[i]));
        tap(&levels, DOWN);
    }
    assert(levels.row == 0);
    Notebook u = {.seed = 15};
    tap(&u, DOWN);
    tap(&u, DOWN);
    tap(&u, ACCEPT);
    assert(u.index_open && u.page == HOME);
    unsigned seen = 0;
    do
    {
        tap(&u, ACCEPT);
        assert(u.reading && strstr(u.lines[0], "1/2"));
        assert(!(seen & (1u << u.term)));
        seen |= 1u << u.term;
        tap(&u, NEXT);
        assert(strstr(u.lines[0], "2/2") && u.lines[1][0]);
        tap(&u, PREV);
        tap(&u, BACK);
        tap(&u, DOWN);
    } while(u.entry);
    assert(seen == (1u << 24) - 1);
    tap(&u, NEXT);
    assert(u.entry == 5);
    tap(&u, PREV);
    tap(&u, BACK);
    assert(!u.index_open && u.row == 2 && u.seed == 15);
    tap(&u, UP);
    tap(&u, UP);
    tap(&u, ACCEPT);
    u.categories = 1 << GENERAL;
    tap(&u, ACCEPT);
    tap(&u, DOWN);
    tap(&u, DOWN);
    for(int i = 0; i < 3; i++)
        tap(&u, ACCEPT);
    assert(u.red.tools == BASE_TOOLS);
    tap(&u, ACCEPT);
    unsigned saved = u.red.saved;
    // Exercise the glossary mapping after a full collection.
    u.red.tools = (1u << (ALL_FILES + 1)) - 1;
    for(unsigned i = 0; i < COMMANDS; i++)
    {
        assert(u.red.screen == TOOLS && u.red.cursor == i);
        tap(&u, HOLD_A);
        assert(u.reading && u.term == i && u.lines[1][0]);
        u.now += 7;
        tap(&u, NEXT);
        tap(&u, BACK);
        assert(!u.reading && !u.red.hints && u.red.saved == saved);
        assert(u.red.started == u.now && i == u.red.cursor);
        tap(&u, DOWN);
    }
    tap(&u, ACCEPT);
    tap(&u, DOWN);
    tap(&u, HOLD_A);
    assert(strstr(u.lines[0], "Hidden file"));
    tap(&u, BACK);
    assert(u.red.screen == TARGET && u.red.cursor == 1);
    tap(&u, ACCEPT);
    tap(&u, HOLD_A);
    tap(&u, BACK);
    assert(u.red.screen == READING && u.red.saved == saved + 1);
    u = (Notebook) {0};
    tap(&u, DOWN);
    tap(&u, ACCEPT);
    tap(&u, ACCEPT);
    u.categories         = 1 << FORENSICS;
    u.enabled[FORENSICS] = 4;
    tap(&u, ACCEPT);
    tap(&u, ACCEPT);
    for(int i = 0; i < 9; i++)
    {
        tap(&u, HOLD_A);
        assert(u.reading);
        tap(&u, BACK);
        tap(&u, ACCEPT);
        tap(&u, HOLD_A);
        assert(u.reading);
        tap(&u, BACK);
        assert(u.page == DETAIL && u.lab.notes.count == 0);
        tap(&u, BACK);
        tap(&u, DOWN);
    }
    puts("Glossary, help overlays, timing and navigation passed");
}
