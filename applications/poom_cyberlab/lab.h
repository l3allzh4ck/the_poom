// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum
{
    LAB_VERSION = 1,
    HOSTS       = 5,
    RECORDS     = 3,
    MAX_ITEMS   = HOSTS * RECORDS
};
typedef struct
{
    uint8_t host, kind;
    uint16_t minute;
    bool guest, changed;
} Record;

typedef struct
{
    uint32_t seed;
    bool blue;
    uint8_t difficulty;
    uint8_t hosts, target, source;
    Record records[MAX_ITEMS];
} World;

typedef struct
{
    uint16_t seen;
    uint8_t pins[RECORDS], count;
    bool solved;
} Notes;

typedef struct
{
    World world;
    Notes notes;
} Lab;

void lab_start(Lab* lab, uint32_t seed, bool blue, unsigned level);
bool lab_open(Lab* lab, unsigned index);
bool lab_pin(Lab* lab, unsigned index);
bool lab_submit(Lab* lab, unsigned host);
bool lab_validate(const World* world);
