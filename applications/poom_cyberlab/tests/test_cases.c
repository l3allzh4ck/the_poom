// SPDX-License-Identifier: MIT
#include "../notebook.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void tap(Notebook* u, Key key)
{
    assert(press(u, key));
    render(u);
}
static void solve_scene(Notebook* u)
{
    assert(u->page == SCENE);
    tap(u, BACK);
    assert(u->page == EXIT_GAME);
    tap(u, BACK);
    assert(u->page == SCENE);
    if(u->row == u->answer)
        tap(u, DOWN);
    tap(u, ACCEPT);
    assert(u->wrong && u->lines[4][0]);
    tap(u, ACCEPT);
    tap(u, UP);
    tap(u, ACCEPT);
    assert(!u->wrong);
}
static void check(unsigned team,
                  unsigned cat,
                  unsigned bits,
                  unsigned level,
                  unsigned seed)
{
    Notebook u = {.seed = seed}, copy;
    if(team)
        tap(&u, DOWN);
    tap(&u, ACCEPT);
    u.categories   = 1u << cat;
    u.enabled[cat] = bits;
    tap(&u, ACCEPT);
    for(unsigned i = 0; i < level; i++)
        tap(&u, DOWN);
    tap(&u, ACCEPT);
    assert(u.page == BRIEF && u.category == cat && u.lines[3][0] &&
           u.lines[4][0]);
    assert(replay_case(&copy, u.lines[0]));
    assert(!memcmp(&copy.red, &u.red, sizeof u.red));
    assert(copy.story == u.story && u.blue == copy.blue &&
           copy.category == cat);
    if(!(bits & (bits - 1)))
        assert(strstr(u.lines[2], "Focus: "));
    if(!u.story)
        return;
    tap(&u, ACCEPT);
    unsigned seen = 0;
    while(u.page == SCENE)
    {
        assert(!(seen & (1u << u.variant)));
        seen |= 1u << u.variant;
        solve_scene(&u);
    }
    Red* r = &u.red;
    assert(u.page == BOOK);
    if(!u.story_only)
    {
        assert(r->screen == DESK && r->entries == 1);
        assert(red_validate(r));
        // Simulate the validated terminal's final selection.
        r->numbers[0]   = (Number) {r->answer / 100, 1};
        r->numbers[1]   = (Number) {r->answer % 100, 2};
        r->selected[0]  = 1;
        r->selected[1]  = 2;
        r->number_count = 2;
        r->progress     = r->length;
        r->screen       = CODE;
        r->digit        = 2;
        tap(&u, ACCEPT);
        solve_scene(&u);
    }
    else
    {
        assert(r->entries == level + 2 && r->number_count == 2);
        assert(r->screen == CODE);
        tap(&u, BACK);
        tap(&u, ACCEPT);
        assert(r->screen == NOTES && u.lines[2][0]);
        tap(&u, BACK);
        tap(&u, DOWN);
        tap(&u, ACCEPT);
        if(level >= 2)
        {
            assert(strstr(u.lines[2], "X X X X"));
            tap(&u, DOWN);
            tap(&u, ACCEPT);
            tap(&u, UP);
            tap(&u, DOWN);
            tap(&u, ACCEPT);
        }
        tap(&u, ACCEPT);
    }
    assert(u.page == WON && u.lab.notes.solved);
}
int main(void)
{
    Notebook u = {0};
    tap(&u, ACCEPT);
    assert(u.categories == 63 && u.page == CATEGORIES);
    tap(&u, DOWN);
    for(int i = 0; i < 5; i++)
    {
        tap(&u, ACCEPT);
        tap(&u, DOWN);
    }
    tap(&u, ACCEPT);
    assert(u.notice && u.categories == 32);
    tap(&u, BACK);
    tap(&u, DOWN);
    tap(&u, ACCEPT);
    assert(u.categories == 33 && u.row == 5);
    tap(&u, DOWN);
    tap(&u, ACCEPT);
    assert(u.notice && u.categories == 33);
    for(unsigned team = 0; team < 2; team++)
        for(unsigned c = 0; c < 6 - team; c++)
        {
            Notebook menu = {0};
            setup_categories(&menu);
            for(unsigned bits = 1; bits <= menu.enabled[c]; bits++)
                for(unsigned level = 0; level < 4; level++)
                    for(unsigned seed = 0; seed < 32; seed++)
                        check(team, c, bits, level, seed);
        }
    puts("Category masks, replay IDs, story choices and transitions passed");
}
