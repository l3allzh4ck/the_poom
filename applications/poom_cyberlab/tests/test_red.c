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
static void choose(Notebook* u, const char* label)
{
    for(int i = 0; i < CAP; i++)
    {
        for(int j = 1; j < 7; j++)
            if(u->lines[j][0] == '>' && !strcmp(u->lines[j] + 1, label))
            {
                tap(u, ACCEPT);
                return;
            }
        tap(u, DOWN);
    }
    fprintf(stderr, "Missing option %s\n", label);
    assert(0);
}
static void command(Notebook* u, unsigned cmd)
{
    assert(u->red.screen == TOOLS);
    for(unsigned i = 0; i <= COMMANDS; i++)
    {
        if(red_highlight(&u->red) == (int)cmd)
        {
            assert(strstr(u->lines[7], cmd == DECODE ? "base64" : verbs[cmd]));
            tap(u, ACCEPT);
            return;
        }
        tap(u, DOWN);
    }
    assert(0);
}
static void back(Notebook* u)
{
    for(int i = 0; i < 5 && u->red.screen != DESK; i++)
        tap(u, BACK);
    assert(u->red.screen == DESK);
}
#include "../tool_art.h"

static void begin(Notebook* u, unsigned level)
{
    tap(u, ACCEPT);
    u->categories = 1;
    if(u->practice)
        u->enabled[GENERAL] = u->practice;
    tap(u, ACCEPT);
    for(unsigned i = 0; i < level; i++)
        tap(u, DOWN);
    tap(u, ACCEPT);
    assert(u->page == BRIEF && u->red.tools == BASE_TOOLS);
    if(level == 3)
        assert(u->red.expert && !u->red.tips && u->red.manual &&
               u->red.length == 5);
    assert(!u->red.known && !u->red.found && !u->red.saved && !u->red.unlock);
    assert(u->lines[0][0] == 'R' && strlen(u->lines[0]) == 18);
    tap(u, ACCEPT);
}
static void pick_id(Notebook* u, unsigned id)
{
    for(unsigned i = 0; i < CAP; i++)
    {
        if(red_highlight(&u->red) == (int)id)
        {
            assert(u->red.screen == BROWSE);
            assert(strncmp(u->lines[6], "Folder ", 7) == 0);
            if(!id)
                assert(!strcmp(u->lines[0], "cd .."));
            assert(u->lines[1 + (i > 4 ? 4 : i)][0] == '>' ||
                   u->red.cursor != i);
            tap(u, ACCEPT);
            return;
        }
        tap(u, DOWN);
    }
    fprintf(stderr, "missing %u in dir %d step %d seed %u\n", id, u->red.cwd,
            u->red.progress, u->red.seed);
    assert(0);
}
static void type_arg(Notebook* u, const char* arg)
{
    assert(u->red.screen == TYPE_ARG);
    while(*arg)
    {
        for(unsigned i = 0; i < 28 && u->lines[4][16] != *arg; i++)
            tap(u, DOWN);
        tap(u, NEXT);
        assert(u->red.input[strlen(u->red.input) - 1] == *arg++);
    }
    tap(u, ACCEPT);
}
static void act(Notebook* u, unsigned cmd, unsigned id)
{
    Red* r          = &u->red;
    uint16_t before = r->tools;
    unsigned file   = cmd == LS ? CAP : id;
    pick_id(u, file);
    if(!file)
        return;
    command(u, cmd == LS && id && !r->manual ? ALL_FILES : cmd);
    if(r->screen == TYPE_ARG)
        type_arg(u, cmd == LS       ? (id ? "-a" : "")
                    : cmd == DECODE ? "-d"
                                    : filters[r->fs[id].tag]);
    if(r->screen == FILTER)
        choose(u, filters[r->fs[id].tag]);
    if(r->screen == TARGET)
        choose(u, id ? "-a  Show hidden" : "Visible only");
    if(before != r->tools)
    {
        assert(r->unlock && strstr(u->lines[0], "NEW TOOL"));
        assert(strstr(u->lines[2], verbs[r->unlock]));
        tap(u, BACK);
        assert(r->unlock);
        tap(u, ACCEPT);
        assert(!r->unlock);
    }
    if(r->screen == READING)
    {
        tap(u, BACK);
        if(r->screen == TYPE_ARG)
            tap(u, BACK);
        if(r->screen == FILTER || r->screen == TARGET)
        {
            assert(r->manual && (cmd == LS || cmd == GREP));
            assert(r->cursor == (cmd == LS ? id : r->filter));
            tap(u, BACK);
        }
        assert(r->screen == TOOLS);
        tap(u, BACK);
        assert(r->screen == BROWSE && red_highlight(r) == (int)file);
    }
}
static void visit(Notebook* u, unsigned id)
{
    Red* r = &u->red;
    while(r->cwd)
        act(u, CD, 0);
    unsigned path[CAP], n = 0;
    for(unsigned p = r->fs[id].parent; p; p = r->fs[p].parent)
        path[n++] = p;
    if(r->manual)
        act(u, LS, 0);
    while(n)
    {
        act(u, CD, path[--n]);
        if(r->manual)
            act(u, LS, 0);
    }
    if(r->fs[id].name[0] == '.')
        act(u, LS, 1);
    assert(r->known & ENTRY_BIT(id));
}
static void read_file(Notebook* u, unsigned id)
{
    visit(u, id);
    act(u, CAT, id);
}
static void play(unsigned seed, unsigned level, unsigned mask)
{
    Notebook u = {.seed = seed, .practice = mask};
    begin(&u, level);
    Red* r = &u.red;
    choose(&u, r->noob ? "ls  List files" : "Browse files");
    read_file(&u, 1);
    assert(r->entries == 1);
    if(seed < 12 && !r->manual)
    {
        read_file(&u, 1);
        assert(r->entries == 1);
        for(unsigned i = 1; i < r->size; i++)
            if(!strcmp(r->fs[i].name, "retired"))
            {
                read_file(&u, i);
                assert(r->entries == 1);
                break;
            }
    }
    for(unsigned i = 0; i < r->length; i++)
    {
        Step* s = &r->trail[i];
        read_file(&u, s->guide);
        if(s->kit)
            read_file(&u, s->kit);
        if(s->inspect)
            read_file(&u, s->inspect);
        visit(&u, s->lock);
        Entry* e = &r->fs[s->lock];
        if(e->type == PHOTO)
            act(&u, FILE_TYPE, s->lock);
        unsigned cmd = e->type == NOISY                     ? GREP
                       : e->type == BINARY                  ? STRINGS
                       : e->type == B64 || e->type == PHOTO ? DECODE
                                                            : CAT;
        act(&u, cmd, s->lock);
        assert(r->progress == i + 1);
        assert(!u.lab.notes.solved);
    }
    {
        while(r->cwd)
        {
            unsigned child = r->cwd;
            tap(&u, BACK);
            assert(r->screen == BROWSE && r->cwd == r->fs[child].parent);
            assert(red_highlight(r) == (int)child);
        }
        back(&u);
    }
    choose(&u, "Findings");
    assert(strstr(u.lines[1], "A:") && strstr(u.lines[1], "B:"));
    assert(r->entries == 1 + 2 * r->length);
    assert(!strstr(u.lines[2], "heartbeat"));
    for(unsigned i = 1; i < r->entries; i++)
        tap(&u, DOWN);
    assert(strstr(u.lines[2], "Go to ") && strstr(u.lines[3], "Read note"));
    tap(&u, DOWN);
    assert(r->cursor == 0);
    back(&u);
    choose(&u, "Submit flag");
    assert(strstr(u.lines[2], "< ") && strstr(u.lines[2], " >"));
    if(r->manual)
    {
        assert(strstr(u.lines[2], "X X X X"));
        tap(&u, DOWN);
        tap(&u, ACCEPT);
        tap(&u, DOWN);
        tap(&u, ACCEPT);
        assert(!strstr(u.lines[2], "X"));
        tap(&u, ACCEPT);
        assert(u.page == BOOK && u.notice);
        if(r->reverse)
            tap(&u, DOWN);
        tap(&u, ACCEPT);
        if(!r->reverse)
            tap(&u, DOWN);
        tap(&u, ACCEPT);
    }
    else
        assert(!strstr(u.lines[2], "X"));
    u.now = 125;
    tap(&u, ACCEPT);
    assert(u.page == WON && u.lab.notes.solved);
    assert(!strcmp(u.lines[0], "Success") && strstr(u.lines[2], "FLAG{") &&
           strstr(u.lines[4], "02:05"));
    for(int i = 1; i < 8; i++)
        if(i != 2 && i != 4)
            assert(!u.lines[i][0]);
    tap(&u, ACCEPT);
    assert(u.page == BRIEF && r->tools == BASE_TOOLS && !r->known &&
           !r->progress && !r->number_count);
}
static void mixed(unsigned seed, unsigned level, unsigned cat, unsigned mask)
{
    Notebook u = {.seed = seed};
    tap(&u, ACCEPT);
    u.categories   = 1u << cat;
    u.enabled[cat] = mask;
    tap(&u, ACCEPT);
    for(unsigned i = 0; i < level; i++)
        tap(&u, DOWN);
    tap(&u, ACCEPT);
    assert(u.page == BRIEF);
    tap(&u, ACCEPT);
    if(u.page == SCENE)
    {
        if(u.answer)
            tap(&u, DOWN);
        tap(&u, ACCEPT);
    }
    assert(u.page == BOOK);
    Red* r = &u.red;
    choose(&u, r->noob ? "ls  List files" : "Browse files");
    read_file(&u, 1);
    for(unsigned i = 0; i < r->length; i++)
    {
        Step* s = &r->trail[i];
        read_file(&u, s->guide);
        if(s->kit)
            read_file(&u, s->kit);
        if(s->inspect)
            read_file(&u, s->inspect);
        visit(&u, s->lock);
        Entry* file = &r->fs[s->lock];
        if(file->inspect || file->type == PHOTO)
            act(&u, FILE_TYPE, s->lock);
        act(&u,
            file->type == CIPHER   ? SHIFT
            : file->type == BINARY ? STRINGS
            : file->type == TEXT   ? CAT
                                   : DECODE,
            s->lock);
        assert(r->progress == i + 1);
    }
    back(&u);
    choose(&u, "Submit flag");
    if(r->manual)
    {
        tap(&u, DOWN);
        tap(&u, ACCEPT);
        tap(&u, UP);
        tap(&u, DOWN);
        tap(&u, ACCEPT);
    }
    tap(&u, ACCEPT);
    if(u.page == SCENE)
    {
        if(u.answer)
            tap(&u, DOWN);
        tap(&u, ACCEPT);
    }
    assert(u.page == WON);
}
static void practice(void)
{
    Notebook u = {0};
    tap(&u, ACCEPT);
    u.categories = 1;
    tap(&u, DOWN);
    tap(&u, NEXT);
    assert(u.page == PRACTICE && u.enabled[GENERAL] == 31);
    for(int i = 0; i < 4; i++)
    {
        tap(&u, ACCEPT);
        tap(&u, DOWN);
    }
    tap(&u, ACCEPT);
    assert(u.enabled[GENERAL] == 16 && u.notice);
    tap(&u, BACK);
    tap(&u, UP);
    tap(&u, ACCEPT);
    tap(&u, ACCEPT);
    assert(strstr(u.lines[2], "Focus: Split clues") && u.practice == 16);
    for(int i = 0; i < 200; i++)
        tap(&u, ACCEPT);
    assert(u.page == BOOK && !u.lab.notes.solved);
}
static void checks(void)
{
    Notebook u = {.practice = 1u << BIN_SKILL};
    begin(&u, 1);
    Red* r = &u.red;
    Step s = r->trail[0];
    choose(&u, "Browse files");
    visit(&u, s.lock);
    pick_id(&u, s.lock);
    command(&u, CAT);
    assert(strstr(u.lines[1], "#?") && strstr(u.lines[2], "Binary data") &&
           strstr(u.lines[3], "strings"));
    assert(!r->progress && r->tools == BASE_TOOLS);
    tap(&u, ACCEPT);
    read_file(&u, s.kit);
    read_file(&u, s.kit);
    assert(!r->unlock);
    red_start(r, 5, 2, 0, 1);
    s = r->trail[0];
    assert(s.kit);
    r->fs[s.kit].name = ".self";
    assert(!red_validate(r));
    red_start(r, 5, 2, 0, 1);
    r->fs[r->trail[0].kit].stage = 1;
    assert(!red_validate(r));
    red_start(r, 5, 2, 0, 8);
    assert(red_validate(r));
    // Long data, high bits and rendering the fifth output line.
    for(unsigned j = r->size; j < 42; j++)
        r->fs[j] = (Entry) {.name = "extra", .parent = 1};
    r->fs[42]        = r->fs[r->trail[0].lock];
    r->size          = 43;
    r->fs[42].parent = 0;
    r->command       = LS;
    r->arg           = 0;
    assert(red_execute(r) && (r->known & ENTRY_BIT(42)));
    r->command = CAT;
    r->arg     = 42;
    assert(red_execute(r));
    r->screen = READING;
    render(&u);
    assert(!strcmp(u.lines[5], r->fs[42].text[4]) && u.lines[5][0]);
    for(int i = 0; i < 8; i++)
        tap(&u, DOWN);
    assert(!strcmp(u.lines[5], r->fs[42].text[9]));
    r->tools |= 1u << GREP;
    r->command = GREP;
    r->filter  = r->fs[42].tag;
    assert(red_execute(r) && (r->found & ENTRY_BIT(42)));
    assert(memcmp(jump[0], jump[1], 512) && memcmp(jump[1], jump[2], 512));
    // Both fists rise together, then clear the sides of the chair.
    for(int frame = 1; frame <= 2; ++frame)
    {
        int top = frame == 1 ? 33 : 25;
        assert((jump[frame][8 * top] & 0x7f) == 0x7f);
        assert((jump[frame][8 * top + 6] & 0xfc) == 0xfc);
        for(int y = 54; y < 64; ++y)
            assert(jump[frame][8 * y] == 0);
    }
    // Raised poses must leave the space beside the chair clear of the resting
    // sleeve.
    for(int frame = 1; frame <= 2; ++frame)
        for(int y = 54; y < 64; ++y)
            for(int x = 39; x <= 51; ++x)
                assert(!(jump[frame][8 * y + x / 8] & (0x80u >> (x % 8))));
    u = (Notebook) {0};
    for(unsigned i = 0; i < 4; i++)
    {
        begin(&u, 2);
        assert(u.red.tips == (i < 3));
        choose(&u, "Browse files");
        pick_id(&u, 1);
        command(&u, CD);
        assert((u.lines[2][0] != 0) == (i < 3));
        back(&u);
        tap(&u, BACK);
        tap(&u, ACCEPT);
    }
}
static void shortcut(Notebook* u)
{
    Red* r          = &u->red;
    unsigned folder = r->cwd, saved = r->saved;
    int file = red_highlight(r);
    for(unsigned i = 0; i < CAP && red_highlight(r) != 0; ++i)
        tap(u, DOWN);
    assert(red_highlight(r) == 0);
    tap(u, DOWN);
    assert(!strcmp(u->lines[0], "Open notebook"));
    tap(u, HOLD_A);
    assert(!u->reading);
    tap(u, ACCEPT);
    assert(r->screen == DESK && r->cwd == folder);
    choose(u, "Findings");
    tap(u, BACK);
    tap(u, BACK);
    assert(r->screen == BROWSE && r->cwd == folder && r->saved == saved);
    assert(red_highlight(r) == file);
    for(unsigned i = 0; i < CAP && red_highlight(r) != 0; ++i)
        tap(u, DOWN);
    tap(u, DOWN);
    tap(u, ACCEPT);
    tap(u, ACCEPT);
    assert(r->screen == BROWSE && r->cwd == folder && r->saved == saved);
}
static void file_first(unsigned level)
{
    Notebook u = {.practice = 1u << FILTER_SKILL};
    begin(&u, level);
    Red* r = &u.red;
    choose(&u, level ? "Browse files" : "ls  List files");
    pick_id(&u, 1);
    assert(r->screen == TOOLS && !strcmp(u.lines[7], "$ ls start.txt"));
    assert(!strcmp(u.lines[1], ">ls start.txt"));
    assert(!strcmp(u.lines[3], level ? " cat start.txt" : " cat start.txt <-"));
    assert(!u.lines[5][0]);
    tap(&u, DOWN);
    assert(!strcmp(u.lines[7], "$ cd start.txt"));
    tap(&u, HOLD_A);
    assert(u.reading && u.term == CD);
    tap(&u, BACK);
    tap(&u, ACCEPT);
    assert(!strcmp(u.lines[1], "Not a directory") && !r->entries);
    tap(&u, BACK);
    assert(red_highlight(r) == CD);
    // Exercise the same target with the entire inventory.
    r->tools = (1u << (ALL_FILES + 1)) - 1;
    render(&u);
    command(&u, DECODE);
    if(level == 3)
        type_arg(&u, "-d");
    assert(!strcmp(u.lines[1], "Invalid input") && !r->entries);
    tap(&u, BACK);
    if(r->screen == TYPE_ARG)
        tap(&u, BACK);
    command(&u, HELP);
    choose(&u, "strings");
    assert(!strcmp(u.lines[0], "help strings") &&
           !strcmp(u.lines[1], descriptions[STRINGS]));
    tap(&u, ACCEPT);
    Step s = r->trail[0];
    visit(&u, s.lock);
    pick_id(&u, s.lock);
    command(&u, GREP);
    if(level == 3)
    {
        type_arg(&u, "X");
        assert(!strcmp(u.lines[1], "No matches") && !r->progress);
        tap(&u, BACK);
        tap(&u, PREV);
        type_arg(&u, filters[r->fs[s.lock].tag]);
    }
    if(level == 2)
    {
        assert(r->screen == FILTER && strstr(u.lines[7], "$ grep RED"));
        choose(&u, filters[(r->fs[s.lock].tag + 1) % 3]);
        assert(!r->progress && !r->entries);
        tap(&u, BACK);
        choose(&u, filters[r->fs[s.lock].tag]);
    }
    assert(r->screen == READING && r->progress == 1 && r->entries == 1);
    assert(!strstr(u.lines[1], "heartbeat"));
    tap(&u, ACCEPT);
    pick_id(&u, CAP);
    command(&u, level >= 2 ? LS : ALL_FILES);
    if(level == 3)
    {
        type_arg(&u, "-x");
        assert(!strcmp(u.lines[1], "Invalid option"));
        tap(&u, BACK);
        tap(&u, PREV);
        type_arg(&u, "a");
    }
    if(level == 2)
    {
        tap(&u, DOWN);
        assert(!strcmp(u.lines[7], "$ ls -a"));
        tap(&u, ACCEPT);
    }
    assert(!strcmp(u.lines[0], "ls -a"));
}
static void long_rows(void)
{
    Notebook u = {.practice = 4};
    begin(&u, 0);
    Red* r = &u.red;
    choose(&u, "ls  List files");
    r->tools |= 1u << STRINGS;
    unsigned file = r->trail[0].lock;
    visit(&u, file);
    pick_id(&u, file);
    assert(!strcmp(u.lines[4], " strings firmware~ <-"));
    tap(&u, UP);
    assert(!strcmp(u.lines[7], "$strings firmware.bin"));
    tap(&u, ACCEPT);
    assert(!strcmp(u.lines[0], "strings firmware.bin"));
    assert(r->progress == 1);
}

static void navigation(void)
{
    Notebook u = {.practice = 1};
    Red* r     = &u.red;
    begin(&u, 1);
    assert(!strcmp(u.lines[1], ">Browse files") && !u.lines[6][0]);
    choose(&u, "Findings");
    tap(&u, BACK);
    assert(r->screen == DESK && !strcmp(u.lines[2], ">Findings"));
    choose(&u, "Mission brief");
    tap(&u, BACK);
    assert(r->screen == DESK && !strcmp(u.lines[5], ">Mission brief"));
    choose(&u, "Browse files");
    unsigned folder = r->trail[0].folder;
    act(&u, CD, folder);
    act(&u, CAT, r->trail[0].guide);
    assert(r->cwd == folder && red_highlight(r) == r->trail[0].guide);
    shortcut(&u);
    tap(&u, BACK);
    assert(!r->cwd && r->screen == BROWSE && red_highlight(r) == (int)folder);
    tap(&u, BACK);
    assert(r->screen == DESK && r->cursor == 0);

    u = (Notebook) {0};
    begin(&u, 2);
    choose(&u, "Browse files");
    folder = r->trail[0].folder;
    pick_id(&u, folder);
    command(&u, CAT);
    assert(!strcmp(u.lines[1], "Is a directory") && !r->cwd);
    tap(&u, BACK);
    assert(r->screen == TOOLS && red_highlight(r) == CAT);
    command(&u, LS);
    assert(r->screen == READING && !r->cwd && strstr(u.lines[1], "note"));
    tap(&u, BACK);
    tap(&u, BACK);
    assert(r->screen == BROWSE && red_highlight(r) == (int)folder);
    act(&u, CD, folder);
    assert(r->cwd == folder);
    tap(&u, BACK);
    assert(!r->cwd && red_highlight(r) == (int)folder);
    tap(&u, BACK);
    choose(&u, "Command history");
    tap(&u, DOWN);
    tap(&u, ACCEPT);
    tap(&u, BACK);
    assert(r->screen == HISTORY && r->cursor == 1);
    tap(&u, BACK);
    assert(r->screen == DESK && !strcmp(u.lines[5], ">Command history"));
}
int main(void)
{
    for(unsigned cmd = GREP; cmd <= ALL_FILES; cmd++)
    {
        Notebook card = {.page = BOOK, .red.unlock = cmd};
        render(&card);
        for(unsigned row = 0; row < 8; row++)
            assert(strlen(card.lines[row]) <= 10);
        assert(card.lines[4][0] && card.lines[5][0]);
    }
    for(unsigned i = 0; i < 60; i++)
    {
        mixed(i, i % 4, REVERSE, 1);
        mixed(i, i % 4, CRYPTO, 2 + i % 2);
        mixed(i, i % 4, FORENSICS, 7);
    }
    for(unsigned level = 0; level < 4; ++level)
        file_first(level);
    long_rows();
    navigation();
    practice();
    checks();
    Red r, copy;
    unsigned covered = 0;
    for(unsigned seed = 0; seed < 10000; seed++)
        for(unsigned level = 0; level < 4; level++)
        {
            unsigned mask = seed % 31 + 1;
            red_start(&r, seed, level, 0, mask);
            red_start(&copy, seed, level, 0, mask);
            assert(!memcmp(&r, &copy, sizeof r));
            assert(r.length == level + 2 && r.size < CAP);
            assert(red_validate(&r));
            assert(!memcmp(&r, &copy, sizeof r));
            for(unsigned i = 0; i < r.length; i++)
            {
                Step s = r.trail[i];
                assert(mask & (1u << s.skill));
                covered |= 1u << r.fs[s.lock].type;
            }
            for(unsigned i = 0; i < r.size; i++)
                if(r.fs[i].type == KIT)
                {
                    unsigned skill[] = {0, 0, 0, 8, 2, 2, 4, 31, 32, 1};
                    assert(mask & skill[r.fs[i].kit]);
                }
            play(seed, level, mask);
        }
    assert((covered & 0x6e) == 0x6e);
    puts("40000 Red replays and 40000 menu playthroughs passed");
}
