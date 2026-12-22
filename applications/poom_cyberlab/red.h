// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stdint.h>
enum
{
    LS,
    CD,
    CAT,
    GREP,
    FILE_TYPE,
    DECODE,
    STRINGS,
    HELP,
    SHIFT,
    COMMANDS,
    ALL_FILES = COMMANDS
};
enum
{
    DIR,
    TEXT,
    B64,
    BINARY,
    LOCKED,
    NOISY,
    PHOTO,
    CIPHER,
    KIT
};
enum
{
    DESK,
    TOOLS,
    FILTER,
    TARGET,
    KIT_LIST,
    FILES,
    NOTES,
    HISTORY,
    RECALL,
    HINT,
    CODE,
    BROWSE,
    READING,
    TYPE_ARG
};
enum
{
    HIDE_SKILL,
    ENC_SKILL,
    BIN_SKILL,
    FILTER_SKILL,
    PAIR_SKILL,
    SHIFT_SKILL,
    SKILLS,
    ALL_SKILLS = 31
};
enum
{
    CAP        = 64,
    LOG_SIZE   = 12,
    ROWS       = 5,
    CONTENT    = 10,
    MAX_LINES  = 20,
    MAX_STEPS  = 5,
    BASE_TOOLS = 7
};
#define ENTRY_BIT(i) (UINT64_C(1) << (i))
typedef char Line[22];
typedef struct
{
    const char* name;
    bool clue, inspect;
    uint8_t parent, type, stage, kit, tag, part, step;
    Line text[CONTENT];
} Entry;
typedef struct
{
    Line command, body[MAX_LINES];
    uint8_t count;
} Result;
typedef struct
{
    uint8_t folder, guide, lock, kit, inspect, skill;
} Step;
typedef struct
{
    uint8_t value, part;
} Number;
typedef struct
{
    Entry fs[CAP];
    Step trail[MAX_STEPS];
    uint32_t seed;
    uint16_t answer;
    uint8_t size, skills, length;
    bool manual, expert, noob, reverse, tips;
    Line rule;
    // Everything from log onwards belongs to one player's run.
    Result log[LOG_SIZE];
    // Immutable case files supply the text. Keep only discovery order.
    uint8_t journal[CAP], entries;
    uint64_t known, found, identified;
    uint32_t started, elapsed;
    uint16_t tools;
    uint8_t cwd, progress, hints, saved, unlock, screen, cursor, command,
        filter, arg, digit, scroll;
    // Save menu item IDs, since collecting a tool can reorder a list.
    uint8_t focus[TYPE_ARG + 1], result_from;
    char input[9];
    uint8_t letter;
    Number numbers[3];
    uint8_t number_count, selected[2];
} Red;
void red_start(Red*, uint32_t, unsigned, uint32_t, unsigned);
void red_programs(Red*, const char*);
bool red_execute(Red*);
bool red_validate(Red*);
bool red_submit(const Red*);
bool red_has(const Red*, unsigned);
unsigned red_commands(const Red*, uint8_t*);
extern const char *const verbs[], *const filters[], *const skills[],
                                                        *const descriptions[];
// A zero listing means the working directory. Other values name an ls target.
bool red_typed(Red*, unsigned file);
bool red_execute_at(Red*, unsigned listing);
void red_line(const Red*,
              unsigned command,
              unsigned arg,
              unsigned filter,
              unsigned listing,
              Line out);
