// SPDX-License-Identifier: MIT
// Checks the parts of a case that sit off the main route: spare logins,
// old logins that fail, and the different route shapes.
#include "walk.h"
#include <stdio.h>
#include <string.h>

static ClWorld w;
static Walker k;

// cd to a folder the long way, with ls -a before each step.
static bool walk_to(unsigned dir)
{
    unsigned chain[12], n = 0;
    for(unsigned at = dir; w.node[at].parent != NONE && n < 12; at = w.node[at].parent)
        chain[n++] = at;
    if(!walk_do(&k, "cd", "/", NULL, NULL))
        return false;
    while(n--)
    {
        walk_do(&k, "ls", (k.p.unlocks >> U_LSA & 1u) ? "-a" : "", NULL, NULL);
        if(!walk_do(&k, "cd", w.node[chain[n]].name, NULL, NULL))
            return false;
    }
    walk_do(&k, "ls", (k.p.unlocks >> U_LSA & 1u) ? "-a" : "", NULL, NULL);
    return !k.failed;
}

static void start(unsigned level, uint32_t seed)
{
    cl_generate(&w, level, seed);
    memset(&k, 0, sizeof k);
    k.w = &w;
    cl_begin(&w, &k.p);
    k.p.unlocks = 0xFFFFFFu; // every tool, so only the route is tested
}

int main(void)
{
    unsigned bad = 0;
    for(unsigned level = LV_BEGIN; level < LEVELS; level++)
    {
        unsigned alt = 0, alt_ok = 0, stale = 0, stale_ok = 0, shapes[SHAPES] = {0};
        unsigned back_ok = 0, local = 0;
        for(uint32_t seed = 1; seed <= 3000; seed++)
        {
            start(level, seed * 2654435761u);
            shapes[w.shape]++;
            local += w.local_decoder;
            if(w.shape == SH_BACK && w.node[w.target].box == 0)
                back_ok++;
            // A spare login on the first box opens the second one too.
            for(unsigned i = 0; i < w.nnodes; i++)
            {
                const ClNode* n = &w.node[i];
                if(n->box || n->pay == NONE || !strcmp(n->name, "login.txt"))
                    continue;
                if(strcmp(n->name, "spare_key.txt") && strcmp(n->name, "auth.log"))
                    continue;
                alt++;
                unsigned need = w.pay[n->pay].grant[0][1];
                if(!walk_to(n->parent))
                    break;
                if(n->kind == N_LOG)
                    walk_do(&k, "grep", "admin", n->name, NULL);
                else
                    walk_do(&k, "cat", n->name, NULL, NULL);
                if(!k.failed && w.box[need].known &&
                   walk_do(&k, "ssh", w.box[need].login, NULL, NULL) && k.p.box == need)
                    alt_ok++;
                break;
            }
            // An old login can be picked but never gets you in.
            start(level, seed * 2654435761u);
            for(unsigned i = 0; i < w.nnodes; i++)
            {
                const ClNode* n = &w.node[i];
                if(n->box || n->lead == NONE)
                    continue;
                stale++;
                if(!walk_to(n->parent) || !walk_do(&k, "cat", n->name, NULL, NULL))
                    break;
                if(walk_do(&k, "ssh", w.stale[n->lead], NULL, NULL) && k.p.box == 0 &&
                   !strcmp(k.out[0], "Permission denied,"))
                    stale_ok++;
                break;
            }
        }
        printf("level %u: shapes %u/%u/%u/%u, back-trip targets %u of %u, local decoder %u\n",
               level, shapes[0], shapes[1], shapes[2], shapes[3], back_ok, shapes[SH_BACK], local);
        printf("         spare logins %u of %u work, old logins %u of %u fail as they should\n",
               alt_ok, alt, stale_ok, stale);
        bad += (alt - alt_ok) + (stale - stale_ok);
        if(!alt || !stale)
            bad++;
    }
    printf(bad ? "FAIL\n" : "PASS\n");
    return bad != 0;
}
