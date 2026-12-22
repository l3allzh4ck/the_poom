// SPDX-License-Identifier: MIT
#include "lab.h"

static uint32_t draw(uint32_t* state, unsigned limit)
{
    *state = *state * UINT32_C(1664525) + UINT32_C(1013904223);
    return (*state >> 8) % limit;
}

void lab_start(Lab* lab, uint32_t seed, bool blue, unsigned level)
{
    *lab          = (Lab) {0};
    World* w      = &lab->world;
    w->seed       = seed;
    w->blue       = blue;
    w->difficulty = level;
    if(!blue)
        return;
    w->hosts  = level == 3 ? HOSTS : level == 2 ? 4 : 3;
    w->target = draw(&seed, w->hosts);
    (void)draw(&seed, 90);  // Preserve existing Blue Team seeds.
    w->source = (w->target + 1 + draw(&seed, w->hosts - 1)) % w->hosts;

    // Only the affected host combines a guest session with a changed file.
    // Other guest sessions are read-only. Staff changes are expected.
    for(unsigned h = 0; h < w->hosts; ++h)
    {
        unsigned time = 480 + draw(&seed, 300);
        bool guest    = h == w->target || h == w->source;
        for(unsigned k = 0; k < RECORDS; ++k)
        {
            unsigned i = RECORDS * h + k;
            time += 1 + draw(&seed, 8);
            w->records[i] =
                (Record) {h, k, time, guest, !guest || h == w->target};
            unsigned j    = draw(&seed, i + 1);
            Record tmp    = w->records[i];
            w->records[i] = w->records[j];
            w->records[j] = tmp;
        }
    }
}

bool lab_open(Lab* lab, unsigned index)
{
    const World* w = &lab->world;
    Notes* n       = &lab->notes;
    if(index >= w->hosts * (w->blue ? RECORDS : 1))
        return false;
    n->seen |= 1u << index;

    return true;
}

bool lab_pin(Lab* lab, unsigned index)
{
    Notes* n = &lab->notes;
    if(!lab->world.blue || index >= MAX_ITEMS || !(n->seen & (1u << index)))
        return false;
    for(unsigned i = 0; i < n->count; ++i)
    {
        if(n->pins[i] != index)
            continue;
        --n->count;
        for(; i < n->count; ++i)
            n->pins[i] = n->pins[i + 1];
        return true;
    }
    if(n->count == RECORDS)
        return false;
    n->pins[n->count++] = index;
    return true;
}

bool lab_submit(Lab* lab, unsigned host)
{
    Notes* n       = &lab->notes;
    const World* w = &lab->world;
    if(host != w->target)
        return false;
    if(w->blue)
    {
        if(n->count != RECORDS)
            return false;
        for(unsigned i = 0; i < RECORDS; ++i)
        {
            const Record* r = &w->records[n->pins[i]];
            if(r->host != host || r->kind != i)
                return false;
        }
    }
    else
        return false;
    n->solved = true;
    return true;
}

bool lab_validate(const World* w)
{
    if(w->hosts != (w->difficulty == 3   ? HOSTS
                    : w->difficulty == 2 ? 4
                                         : 3) ||
       w->target >= w->hosts || w->source >= w->hosts || w->source == w->target)
        return false;
    Lab replay = {.world = *w};
    if(w->blue)
    {
        // Index the public evidence, checking for missing or duplicate records.
        uint8_t index[HOSTS][RECORDS] = {0};
        for(unsigned i = 0; i < w->hosts * RECORDS; ++i)
        {
            const Record* r = &w->records[i];
            if(r->host >= w->hosts || r->kind >= RECORDS ||
               index[r->host][r->kind])
                return false;
            index[r->host][r->kind] = i + 1;
        }
        for(unsigned h = 0; h < w->hosts; ++h)
        {
            unsigned previous  = 0;
            const Record* auth = &w->records[index[h][0] - 1];
            for(unsigned k = 0; k < RECORDS; ++k)
            {
                unsigned i      = index[h][k] - 1;
                const Record* r = &w->records[i];
                if(r->guest != auth->guest || r->changed != auth->changed ||
                   r->minute <= previous || r->minute >= 1440)
                    return false;
                previous = r->minute;
                if(h == w->target &&
                   (!lab_open(&replay, i) || !lab_pin(&replay, i)))
                    return false;
            }
            if((auth->guest && auth->changed) != (h == w->target))
                return false;
        }
    }
    else
        return false;
    return lab_submit(&replay, w->target);
}
