// SPDX-License-Identifier: MIT
#pragma once
#include "lab.h"
#include "red.h"

typedef enum
{
    UP,
    DOWN,
    ACCEPT,
    BACK,
    HOLD_A,
    PREV,
    NEXT
} Key;
typedef enum
{
    HOME,
    CATEGORIES,
    SCENE,
    LEVEL,
    PRACTICE,
    BRIEF,
    BOOK,
    DETAIL,
    REPORT,
    EXIT_GAME,
    WON,
    ERROR_PAGE
} Page;
typedef struct
{
    Lab lab;
    Red red;
    uint32_t now, case_started, elapsed;
    uint8_t practice, intermediate_count;
    uint8_t categories, category, enabled[6], editing, difficulty;
    uint8_t story, scene, scenes, variant, answer;
    bool records, wrong, story_only;
    Page resume;
    uint32_t seed;
    Page page;
    unsigned row, item, choice;
    bool blue, noob;
    bool index_open, reading;
    uint8_t entry, term, leaf;
    uint32_t read_start;
    const char* notice;
    char lines[8][22];
} Notebook;

void render(Notebook* ui);
bool press(Notebook* ui, Key key);
void red_press(Notebook* u, Key key);
void red_render(Notebook* u);
bool guide_key(Notebook* u, Key key);
void guide_render(Notebook* u);

int red_highlight(const Red* r);

enum
{
    GENERAL,
    FORENSICS,
    CRYPTO,
    REVERSE,
    WEB,
    BINARY_STORY,
    CATEGORY_COUNT
};
void setup_categories(Notebook*);
void category_key(Notebook*, Key);
void category_render(Notebook*);
bool scenes_valid(const Notebook*);
void specialize_case(Notebook*);
void prepare_case(Notebook*);
void case_brief(Notebook*);
void scene_render(Notebook*);
void scene_key(Notebook*, Key);
bool replay_case(Notebook*, const char*);
