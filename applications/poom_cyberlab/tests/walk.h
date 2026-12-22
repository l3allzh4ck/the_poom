// SPDX-License-Identifier: MIT
#pragma once
#include "../cl.h"

typedef struct
{
    ClWorld* w;
    ClPlay p;
    bool failed, verbose, use_paths;
    unsigned steps, last;
    ClLine out[OUT_LINES];
    char rec[200][4][24]; // every command, as the labels picked
    unsigned nrec;
} Walker;

bool walk_pick(const ClWorld* w, const ClPlay* p, uint8_t* sel, unsigned slot, const char* label);
bool walk_do(Walker* k, const char* a, const char* b, const char* c, const char* d);
bool walk_solve(Walker* k);
