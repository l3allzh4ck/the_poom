// SPDX-License-Identifier: MIT
#include "../notebook.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void input(Notebook* u, Key k)
{
    assert(press(u, k));
    render(u);
}

static void play(unsigned seed, bool blue, unsigned level)
{
    Notebook u = {.seed = seed};
    if(blue)
        input(&u, DOWN);
    input(&u, ACCEPT);
    u.categories         = 1 << FORENSICS;
    u.enabled[FORENSICS] = 4;
    input(&u, ACCEPT);

    for(unsigned i = 0; i < level; i++)
        input(&u, DOWN);
    input(&u, ACCEPT);
    assert(u.page == BRIEF);
    input(&u, ACCEPT);
    assert(u.page == BOOK);
    Lab* l   = &u.lab;
    World* w = &l->world;
    Lab copy;
    lab_start(&copy, seed, blue, level);
    assert(!memcmp(w, &copy.world, sizeof(*w)));
    assert(!l->notes.seen && !lab_pin(l, 0));
    unsigned hosts                    = level < 2 ? 3 : level + 2;
    unsigned count                    = blue ? hosts * RECORDS : hosts;
    unsigned answer                   = hosts;
    unsigned evidence[HOSTS][RECORDS] = {0};
    unsigned clues[HOSTS]             = {0};
    for(unsigned i = 0; i < count; ++i)
    {
        input(&u, ACCEPT);
        assert(u.page == DETAIL);
        if(blue)
        {
            const Record* r            = &w->records[i];
            evidence[r->host][r->kind] = i;
            if((level == 3 && r->kind) || (level == 2 && r->kind == 2))
                assert(!strstr(u.lines[2], "guest") &&
                       !strstr(u.lines[2], "staff"));
            if((((level == 3 && r->kind) || (level == 2 && r->kind == 2)) ||
                strstr(u.lines[2], "guest")) &&
               (r->kind == 0 || strstr(u.lines[4], "write") ||
                !strcmp(u.lines[4], "Hash changed")))
                ++clues[r->host];
        }
        input(&u, BACK);
        input(&u, DOWN);
    }
    if(blue)
    {
        for(unsigned h = 0; h < hosts; ++h)
        {
            assert(!lab_submit(l, h));
            if(clues[h] == 3)
            {
                assert(answer == hosts);
                answer = h;
            }
        }
        assert(answer < hosts);
        Lab wrong = *l;
        for(int k = RECORDS - 1; k >= 0; --k)
            assert(lab_pin(&wrong, evidence[answer][k]));
        assert(!lab_submit(&wrong, answer));
        for(unsigned k = 0; k < RECORDS; ++k)
        {
            while(u.row != evidence[answer][k])
                input(&u, DOWN);
            input(&u, ACCEPT);
            input(&u, ACCEPT);
        }
    }
    assert(answer < hosts);
    while(u.row != count)
        input(&u, DOWN);
    input(&u, ACCEPT);
    assert(u.page == REPORT);
    while(u.choice != (answer + 1) % hosts)
        input(&u, DOWN);
    input(&u, ACCEPT);
    assert(!l->notes.solved);
    input(&u, UP);
    input(&u, ACCEPT);
    assert(u.page == WON && l->notes.solved);
    assert(!strcmp(u.lines[0], "Success") && strstr(u.lines[2], "FLAG") &&
           strstr(u.lines[4], "Time") && !u.lines[7][0]);
    input(&u, ACCEPT);
    assert(u.page == BRIEF && !l->notes.seen && !l->notes.count &&
           !l->notes.solved);
    input(&u, ACCEPT);
    input(&u, BACK);
    input(&u, ACCEPT);
    assert(u.page == HOME && press(&u, BACK) && u.page == HOME);
    input(&u, UP);
    assert(press(&u, BACK) && u.row == 3);
    assert(!press(&u, ACCEPT));
}

int main(void)
{
    Lab broken;
    lab_start(&broken, 0, true, true);
    broken.world.records[0] = broken.world.records[1];
    assert(!lab_validate(&broken.world));
    lab_start(&broken, UINT32_MAX, false, true);
    broken.world.source = HOSTS;
    assert(!lab_validate(&broken.world));
    for(unsigned seed = 0; seed < 10000; ++seed)
        for(int mode = 0; mode < 4; mode++)
            play(seed, true, mode);
    printf("40000 Blue cases passed, notebook %zu bytes\n", sizeof(Notebook));
}
