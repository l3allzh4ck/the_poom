// SPDX-License-Identifier: MIT
#include "notebook.h"
#include <stdio.h>
#include <string.h>

static const char* const names[] = {"AUTH", "ACL", "AUDIT"};
static void start(Notebook* u)
{
    u->case_started = u->now;
    lab_start(&u->lab, u->seed++, u->blue, u->difficulty);
    prepare_case(u);
    u->resume = BOOK;
    if(u->records)
        u->page = lab_validate(&u->lab.world) ? BRIEF : ERROR_PAGE;
    else
    {
        bool manual = u->difficulty >= 2;
        if(u->story_only)
        {
            Red* r = &u->red;
            memset(r, 0, sizeof *r);
            r->size    = 1;
            r->manual  = manual;
            r->expert  = u->difficulty == 3;
            r->noob    = u->noob;
            r->started = u->now;
            r->length  = u->scenes;
            r->answer  = 100 * (10 + u->lab.world.seed % 90) + 10 +
                         (u->lab.world.seed / 90 + 31) % 90;
            if(r->answer / 100 == r->answer % 100)
                r->answer += r->answer % 100 == 99 ? -1 : 1;
            strcpy(r->rule, "A then B");
        }
        else
        {
            red_start(&u->red, u->lab.world.seed, u->difficulty, u->now,
                      u->practice);
            specialize_case(u);
        }
        if(u->difficulty == 2 && !u->story_only && u->intermediate_count < 3)
        {
            u->red.tips = true;
            u->intermediate_count++;
        }
        u->page = scenes_valid(u) && (u->story_only || red_validate(&u->red))
                      ? BRIEF
                      : ERROR_PAGE;
    }
    u->row = u->choice = 0;
}

static unsigned items(const Notebook* u)
{
    return u->lab.world.hosts * RECORDS;
}

static void move(unsigned* row, unsigned count, Key key)
{
    *row = (*row + (key == UP ? count - 1 : 1)) % count;
}

bool press(Notebook* u, Key key)
{
    if(u->page == CATEGORIES || u->page == PRACTICE)
    {
        u->notice = NULL;
        category_key(u, key);
        return true;
    }
    if(!u->records && u->page == BOOK && u->red.unlock)
    {
        if(key == ACCEPT)
            u->red.unlock = 0;
        return true;
    }
    if(u->page == BOOK && !u->records && u->red.screen == TYPE_ARG)
    {
        if(key != HOLD_A)
            red_press(u, key);
        return true;
    }
    if(guide_key(u, key))
        return true;
    Lab* l    = &u->lab;
    u->notice = NULL;
    bool nav  = key == UP || key == DOWN;
    if(!u->records && u->page == BOOK)
    {
        u->resume = BOOK;
        red_press(u, key);
        if(u->page == WON && u->scene < u->scenes)
        {
            u->lab.notes.solved = false;
            u->page             = SCENE;
            u->row              = 0;
        }
        return true;
    }
    switch(u->page)
    {
        case HOME:
            if(nav)
                move(&u->row, 4, key);
            else if(key == BACK)
                break;
            else if(u->row == 3)
                return false;
            else if(u->row == 2)
                u->index_open = true;
            else
            {
                u->blue = u->row == 1;
                u->row  = 0;
                setup_categories(u);
            }
            break;
        case CATEGORIES:
        case PRACTICE:
            break;
        case SCENE:
            scene_key(u, key);
            break;
        case LEVEL:
            if(nav)
                move(&u->row, 4, key);
            else if(key == BACK)
                setup_categories(u);
            else
            {
                u->difficulty = u->row;
                u->noob       = u->row == 0;
                start(u);
            }
            break;
        case BRIEF:
            if(!nav)
                u->page = u->scenes && !u->scene ? SCENE : BOOK;
            break;
        case BOOK:
            if(nav)
                move(&u->row, items(u) + 2, key);
            else if(key == BACK)
                u->page = EXIT_GAME;
            else if(u->row == items(u))
                u->page = REPORT;
            else if(u->row > items(u))
                u->page = BRIEF;
            else
            {
                u->item = u->row;
                lab_open(l, u->item);
                u->page = DETAIL;
            }
            break;
        case DETAIL:
            if(key == BACK)
                u->page = BOOK;
            else if(key == ACCEPT)
            {
                {
                    if(!lab_pin(l, u->item))
                        u->notice = "Full. Unpin first";
                    else
                        u->page = BOOK;
                }
            }
            break;
        case REPORT:
            if(nav)
                move(&u->choice, l->world.hosts, key);
            else if(key == BACK)
                u->page = BOOK;
            else if(lab_submit(l, u->choice))
            {
                u->elapsed = u->now - u->case_started;
                u->page    = WON;
            }
            else
                u->notice = "Check host and order";
            break;
        case EXIT_GAME:
            if(key == BACK)
                u->page = u->resume;
            if(key == ACCEPT)
            {
                u->page = HOME;
                u->row  = 0;
            }
            break;
        case WON:
        case ERROR_PAGE:
            if(key == ACCEPT)
                start(u);
            if(key == BACK)
            {
                u->page = HOME;
                u->row  = 0;
            }
            break;
    }
    return true;
}

#define LINE(y, ...) snprintf(u->lines[y], sizeof u->lines[0], __VA_ARGS__)

static void detail(Notebook* u)
{
    const World* w = &u->lab.world;
    {
        const Record* r = &w->records[u->item];
        LINE(0, "%s / LAB-%u", names[r->kind], r->host + 1);
        LINE(2, "%02u:%02u  %s", r->minute / 60, r->minute % 60,
             (u->difficulty == 3 && r->kind) ||
                     (u->difficulty == 2 && r->kind == 2)
                 ? ""
             : r->guest ? "guest"
                        : "staff");
        LINE(3, "ledger.dat");
        const char* events[] = {"Login accepted",
                                r->changed ? "Access: read/write"
                                           : "Access: read",
                                r->changed ? "Hash changed" : "Hash unchanged"};
        LINE(4, "%s", events[r->kind]);
        LINE(7, "A:Pin/unpin B:Back");
    }
}

void render(Notebook* u)
{
    memset(u->lines, 0, sizeof u->lines);
    if(u->reading || u->index_open)
    {
        guide_render(u);
        return;
    }
    if(!u->records && (u->page == BOOK || u->page == WON))
    {
        red_render(u);
        return;
    }
    const World* w = &u->lab.world;
    const Notes* n = &u->lab.notes;
    LINE(7, "A:Select   B:Back");
    switch(u->page)
    {
        case CATEGORIES:
        case PRACTICE:
            category_render(u);
            return;
        case SCENE:
            scene_render(u);
            return;
        case HOME:
        case LEVEL:
        {
            const char* home[] = {"Red Team", "Blue Team", "Glossary", "Exit"};
            const char* levels[] = {"Cyber Noob", "Beginner", "Intermediate",
                                    "Advanced"};
            bool menu            = u->page == HOME;
            LINE(0, "%s", menu ? "_ CYBERLAB" : "DIFFICULTY");
            if(menu)
                LINE(7, "A:Select");
            for(unsigned i = 0; i < 4u; i++)
                LINE(2 + i, "%c %s", u->row == i ? '>' : ' ',
                     menu ? home[i] : levels[i]);
            break;
        }
        case BRIEF:
            case_brief(u);
            break;
        case BOOK:
        {
            LINE(0, "NOTEBOOK  %u/%u", u->row + 1, items(u) + 2);
            unsigned first = u->row > 4 ? u->row - 4 : 0;
            for(unsigned i = first; i < items(u) + 2 && i < first + 5; ++i)
            {
                unsigned y  = 1 + i - first;
                char cursor = u->row == i ? '>' : ' ';
                if(i >= items(u))
                    LINE(y, "%c%s", cursor,
                         i == items(u) ? "Submit" : "Briefing");
                else
                {
                    char mark = (n->seen & (1u << i)) ? '+' : ' ';
                    for(unsigned j = 0; j < n->count; ++j)
                        if(n->pins[j] == i)
                            mark = '1' + j;
                    LINE(y, "%c%c LAB-%u %s", cursor, mark,
                         w->records[i].host + 1, names[w->records[i].kind]);
                }
            }
            if(u->row < items(u))
                LINE(6, "Hold A:Help");
            LINE(7, "A:Open     B:Leave");
            break;
        }
        case DETAIL:
            detail(u);
            break;
        case REPORT:
            LINE(0, "%s", "GUEST WRITE");
            LINE(1, "< LAB-%u >", u->choice + 1);
            for(unsigned i = 0; i < n->count; ++i)
            {
                const Record* r = &w->records[n->pins[i]];
                LINE(2 + i, "%02u:%02u LAB-%u %s", r->minute / 60,
                     r->minute % 60, r->host + 1, names[r->kind]);
            }
            LINE(7, "A:Submit   B:Edit");
            break;
        case EXIT_GAME:
            LINE(0, "EXIT MISSION");
            LINE(2, "Discard this case?");
            LINE(7, "A:Leave    B:Stay");
            break;
        case ERROR_PAGE:
        case WON:
            u->lines[7][0] = 0;
            LINE(0, "%s", u->page == ERROR_PAGE ? "CASE ERROR" : "Success");
            if(u->page == ERROR_PAGE)
                LINE(1, "Invalid case");
            else
            {
                unsigned secs = u->elapsed;
                LINE(2, "FLAG{LAB-%u}", w->target + 1);
                LINE(4, "Time %02u:%02u", secs / 60, secs % 60);
            }
            break;
    }
    if(u->notice)
        LINE(6, "%s", u->notice);
}
