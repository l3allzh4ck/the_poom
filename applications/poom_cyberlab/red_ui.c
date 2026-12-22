// SPDX-License-Identifier: MIT
#include "notebook.h"
#include <stdio.h>
#include <string.h>

static const char* const menu[] = {"Browse files",  "Discovered files",
                                   "Findings",      "Command history",
                                   "Mission brief", "Hints",
                                   "Submit flag",   "Exit mission"};
static void show(Red* r, unsigned screen)
{
    r->scroll = 0;
    r->screen = screen;
    r->cursor = 0;
}

enum
{
    OPEN_NOTEBOOK = CAP + 2,
    MENU_CAP      = CAP + 3
};

// The same list drives both the renderer and selection.
static unsigned options(const Red* r, uint8_t ids[MENU_CAP])
{
    unsigned n = 0;
    switch(r->screen)
    {
        case DESK:
            if(!r->fs[0].name)
            {
                const uint8_t story[] = {2, 6, 4};
                memcpy(ids, story, sizeof story);
                return sizeof story;
            }
            {
                const uint8_t desk[] = {0, 2, 6, 5, 3, 1, 4};
                for(unsigned i = 0; i < sizeof desk; i++)
                    if((r->manual || desk[i] != 3) &&
                       !(r->expert && desk[i] == 5))
                        ids[n++] = desk[i];
                if(r->cwd)
                    ids[n++] = 7;
                return n;
            }
        case BROWSE:
        {
            for(unsigned i = 1; i < r->size; i++)
            {
                const Entry* e = &r->fs[i];
                if(e->parent != r->cwd)
                    continue;
                if(r->known & ENTRY_BIT(i))
                    ids[n++] = i;
            }
            ids[n++] =
                CAP;  // This folder, including ls -a in an empty directory.
            if(r->cwd)
            {
                ids[n++] = 0;
                ids[n++] = OPEN_NOTEBOOK;
            }
            return n;
        }
        case KIT_LIST:
        case TOOLS:
            n = red_commands(r, ids);
            if(!r->manual && red_has(r, ALL_FILES))
                ids[n++] = ALL_FILES;
            return n;
        case FILTER:
            n = 3;
            break;
        case HISTORY:
            n = r->saved;
            break;
        case TARGET:
            if(r->command == HELP)
                return red_commands(r, ids);
            n = 2;
            break;
        case NOTES:
            return r->entries;
        case FILES:
            for(unsigned i = 1; i < r->size; i++)
                if(r->known & ENTRY_BIT(i))
                    ids[n++] = i;
            return n;
        default:
            return 0;
    }
    for(unsigned i = 0; i < n; i++)
        ids[i] = i;
    return n;
}

// Resolve from the same visible list for the footer, long press and execution.
int red_highlight(const Red* r)
{
    uint8_t ids[MENU_CAP];
    return r->cursor < options(r, ids) ? ids[r->cursor] : -1;
}
static int required(const Red* r, unsigned id)
{
    if(id == CAP)
    {
        for(unsigned i = 1; i < r->size; i++)
            if(r->fs[i].parent == r->cwd && r->fs[i].stage <= r->progress &&
               r->fs[i].name[0] == '.' && !(r->known & ENTRY_BIT(i)))
                return ALL_FILES;
        return LS;
    }
    if(r->fs[id].inspect && !(r->identified & ENTRY_BIT(id)))
        return FILE_TYPE;
    switch(r->fs[id].type)
    {
        case LOCKED:
        case DIR:
            return CD;
        case PHOTO:
            if(!(r->identified & ENTRY_BIT(id)))
                return FILE_TYPE;
            return DECODE;
        case CIPHER:
            return SHIFT;
        case B64:
            return DECODE;
        case BINARY:
            return STRINGS;
        case NOISY:
            return GREP;
        default:
            return CAT;
    }
}
// The footer and the simulator resolve the same selection.
typedef struct
{
    unsigned cmd, arg, filter, listing;
} Action;

static Action selection(const Red* r, unsigned choice)
{
    unsigned file = r->focus[BROWSE];
    unsigned cmd  = r->screen == TOOLS ? choice : r->command;
    Action a      = {cmd, file, 0, 0};
    if(cmd == LS || cmd == ALL_FILES)
    {
        a.cmd     = LS;
        a.arg     = r->screen == TARGET ? choice : cmd == ALL_FILES;
        a.listing = file == CAP ? 0 : file;
    }
    else if(cmd == HELP)
        a.arg = r->screen == TARGET ? choice : LS;
    else if(cmd == GREP)
    {
        if(r->screen == FILTER)
            a.filter = choice;
        else if(!r->manual && file < CAP && r->fs[file].type == NOISY)
            a.filter = r->fs[file].tag;
    }
    return a;
}
static const Result* output(const Red* r)
{
    if(r->screen != RECALL)
        return r->log;
    return &r->log[r->cursor];
}

static void browse(Red* r)
{
    r->command = LS;
    r->arg     = 0;
    red_execute(r);
    show(r, BROWSE);
}

static void restore(Red* r, unsigned screen)
{
    show(r, screen);
    uint8_t ids[MENU_CAP];
    unsigned n = options(r, ids);
    for(unsigned i = 0; i < n; ++i)
        if(ids[i] == r->focus[screen])
        {
            r->cursor = i;
            break;
        }
}

static void parent_folder(Red* r, unsigned child)
{
    // Refresh the parent in case a completed clue revealed a new sibling.
    browse(r);
    r->focus[BROWSE] = child;
    restore(r, BROWSE);
}

static const char* alphabet(const Red* r)
{
    return r->command == GREP ? "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                              : "-abcdefghijklmnopqrstuvwxyz";
}

static void type_key(Red* r, Key key)
{
    const char* letters = alphabet(r);
    unsigned n = strlen(letters), len = strlen(r->input);
    if(key == BACK)
        restore(r, TOOLS);
    else if(key == UP || key == DOWN)
        r->letter = (r->letter + (key == UP ? n - 1 : 1)) % n;
    else if(key == NEXT && len < sizeof r->input - 1)
    {
        r->input[len]     = letters[r->letter];
        r->input[len + 1] = 0;
    }
    else if(key == PREV && len)
        r->input[len - 1] = 0;
    else if(key == ACCEPT)
    {
        red_typed(r, r->focus[BROWSE]);
        r->result_from = TYPE_ARG;
        show(r, READING);
    }
}

void red_press(Notebook* u, Key key)
{
    Red* r = &u->red;
    if(r->screen == TYPE_ARG)
    {
        type_key(r, key);
        return;
    }
    uint8_t ids[MENU_CAP] = {0};
    unsigned n = options(r, ids), id = ids[r->cursor];
    if(key == BACK)
    {
        switch(r->screen)
        {
            case DESK:
                if(r->cwd)
                    restore(r, BROWSE);
                else
                    u->page = EXIT_GAME;
                break;
            case BROWSE:
                if(r->cwd)
                {
                    unsigned child = r->cwd;
                    r->cwd         = r->fs[child].parent;
                    parent_folder(r, child);
                }
                else
                    restore(r, DESK);
                break;
            case TOOLS:
                restore(r, BROWSE);
                break;
            case FILTER:
            case TARGET:
                restore(r, TOOLS);
                break;
            case READING:
                restore(r, r->result_from);
                break;
            case RECALL:
                restore(r, HISTORY);
                break;
            case CODE:
                if(r->manual && r->digit)
                {
                    --r->digit;
                    break;
                }
                restore(r, DESK);
                break;
            default:
                restore(r, DESK);
                break;
        }
        return;
    }
    if(key == UP || key == DOWN)
    {
        if(r->screen == READING || r->screen == RECALL)
        {
            if(key == UP && r->scroll)
                r->scroll--;
            if(key == DOWN && r->scroll + ROWS < output(r)->count)
                r->scroll++;
        }
        else if(r->screen == CODE && r->manual && r->digit < 2 &&
                r->number_count)
        {
            unsigned total = r->number_count;
            unsigned value = r->selected[r->digit];
            r->selected[r->digit] =
                !value ? 1
                       : 1 + (value - 1 + (key == UP ? total - 1 : 1)) % total;
        }
        else if(n)
        {
            r->cursor = (r->cursor + (key == UP ? n - 1 : 1)) % n;
        }
        return;
    }
    if(r->screen == BROWSE && id == OPEN_NOTEBOOK)
    {
        show(r, DESK);
        return;
    }
    if(n)
        r->focus[r->screen] = id;
    switch(r->screen)
    {
        case DESK:
            switch(id)
            {
                case 0:
                    if(!r->cwd)
                        browse(r);
                    restore(r, BROWSE);
                    break;
                case 1:
                    show(r, r->manual ? FILES : KIT_LIST);
                    break;
                case 2:
                    show(r, NOTES);
                    break;
                case 3:
                    show(r, HISTORY);
                    break;
                case 4:
                    u->page = BRIEF;
                    break;
                case 5:
                    show(r, HINT);
                    break;
                case 6:
                    show(r, CODE);
                    r->digit = 0;
                    break;
                case 7:
                    u->page = EXIT_GAME;
                    break;
            }
            break;
        case BROWSE:
            if(!id)
            {
                unsigned child = r->cwd;
                r->cwd         = r->fs[child].parent;
                parent_folder(r, child);
            }
            else
                show(r, TOOLS);
            break;
        case READING:
            restore(r, BROWSE);
            break;
        case KIT_LIST:
            guide_key(u, HOLD_A);
            break;
        case TOOLS:
        case FILTER:
        case TARGET:
        {
            Action a   = selection(r, id);
            r->command = a.cmd;
            if(r->screen == TOOLS)
            {
                if(r->expert && (a.cmd == GREP || a.cmd == DECODE ||
                                 (a.cmd == LS && red_has(r, ALL_FILES))))
                {
                    r->input[0] = 0;
                    r->letter   = 0;
                    show(r, TYPE_ARG);
                    break;
                }
                if(a.cmd == HELP ||
                   (r->manual && a.cmd == LS && red_has(r, ALL_FILES)))
                {
                    show(r, TARGET);
                    break;
                }
                if(a.cmd == GREP && r->manual)
                {
                    show(r, FILTER);
                    break;
                }
            }
            r->arg         = a.arg;
            r->filter      = a.filter;
            r->result_from = r->screen;
            if(red_execute_at(r, a.listing) && a.cmd == CD && a.arg != CAP)
                browse(r);
            else
                show(r, READING);
            break;
        }
        case FILES:
            restore(r, DESK);
            break;
        case NOTES:
            restore(r, DESK);
            break;
        case HISTORY:
            if(n)
            {
                show(r, RECALL);
                r->cursor = id;
            }
            break;
        case RECALL:
            restore(r, DESK);
            break;
        case HINT:
            if(r->hints < 2)
                r->hints++;
            break;
        case CODE:
            if(r->manual && r->digit < 2)
            {
                if(!r->selected[r->digit])
                {
                    u->notice = "Choose with Up/Down";
                    break;
                }
                r->digit++;
                break;
            }
            if(red_submit(r))
            {
                r->elapsed          = u->now - r->started;
                u->lab.notes.solved = true;
                u->page             = WON;
            }
            else
            {
                r->digit  = 0;
                u->notice = r->expert                  ? "Incorrect flag"
                            : r->progress == r->length ? "Check the order"
                                                       : "Follow more clues";
            }
            break;
    }
}

#define L(y, ...) snprintf(u->lines[y], 22, __VA_ARGS__)
static void label(const Red* r, unsigned id, Line text)
{
    const Entry* e   = &r->fs[id];
    const char* name = "";
    switch(r->screen)
    {
        case DESK:
            name = !r->manual && !id
                       ? (r->noob ? "ls  List files" : "Browse files")
                   : !r->manual && id == 1 ? "Tools"
                                           : menu[id];
            break;
        case KIT_LIST:
        case TOOLS:
            name = verbs[id];
            break;
        case FILTER:
            name = filters[id];
            break;
        case TARGET:
            if(r->command == LS)
                name = id ? "-a  Show hidden" : "Visible only";
            else
                name = verbs[id];
            break;
        case FILES:
            snprintf(text, 22, "%s%s%s%s",
                     e->parent ? r->fs[e->parent].name : "", "/", e->name,
                     e->type == DIR ? "/" : "");
            return;
        case HISTORY:
            name = r->log[id].command;
            break;
    }
    snprintf(text, 22, "%s", name);
}

static const char* part_name(unsigned p)
{
    return p == 4 ? "Expired" : p == 1 ? "A / Left" : "B / Right";
}
static void flag_screen(Notebook* u)
{
    Red* r        = &u->red;
    char digits[] = "< X X X X >";
    for(unsigned i = 0; i < 2; i++)
    {
        unsigned selected = r->selected[i];
        if(!selected)
            continue;
        Number num        = r->numbers[selected - 1];
        digits[2 + 4 * i] = '0' + num.value / 10;
        digits[4 + 4 * i] = '0' + num.value % 10;
        if(r->manual)
            L(4 + i, "%c %s %02u", r->digit == i ? '>' : ' ',
              part_name(num.part), num.value);
    }
    L(0, "SUBMIT FLAG");
    L(1, "%s", r->rule);
    L(2, "     %s", digits);
    if(r->manual && r->digit < 2)
    {
        if(!r->selected[r->digit])
            L(4 + r->digit, "> Pick %s", r->digit ? "right" : "left");
        L(3, "%s", r->number_count ? "Up/down: findings" : "No numbers found");
    }
    if(u->notice)
        L(6, "%s", u->notice);
    L(7, "%s",
      r->manual && r->digit < 2 ? "A:Set      B:Back" : "A:Submit   B:Back");
}

static void command_text(const Red* r, unsigned choice, Line text)
{
    Action a = selection(r, choice);
    red_line(r, a.cmd, a.arg, a.filter, a.listing, text);
    if(r->screen != TOOLS)
        return;
    unsigned file    = r->focus[BROWSE];
    const char* name = file == CAP ? "." : r->fs[file].name;
    if(a.cmd == HELP)
        snprintf(text, 22, "help ...");
    else if(a.cmd == GREP && r->manual)
        snprintf(text, 22, "grep ? %.12s", name);
    else if(a.cmd == DECODE && r->expert)
        snprintf(text, 22, "base64 ? %.12s", name);
}

void red_render(Notebook* u)
{
    Red* r = &u->red;
    if(r->unlock)
    {
        static const char* const caption[][2] = {
            [GREP]      = {"Find text", "in a file"},
            [FILE_TYPE] = {"Check the", "file type"},
            [DECODE]    = {"Decode", "Base64"},
            [STRINGS]   = {"Read text", "in data"},
            [SHIFT]     = {"Undo a", "Caesar key"},
            [HELP]      = {"Get tool", "tips"},
            [ALL_FILES] = {"See hidden", "files"}};
        L(0, " NEW TOOL");
        L(2, "%s", verbs[r->unlock]);
        L(4, "%s", caption[r->unlock][0]);
        L(5, "%s", caption[r->unlock][1]);
        L(7, "A:Continue");
        return;
    }
    if(u->page == WON)
    {
        L(0, "Success");
        L(2, "FLAG{%04u}", r->answer);
        L(4, "Time %02u:%02u", (unsigned)r->elapsed / 60,
          (unsigned)r->elapsed % 60);
        return;
    }
    L(7, "A:Select   B:Back");
    if(r->screen == CODE)
    {
        flag_screen(u);
        return;
    }
    if(r->screen == HINT)
    {
        L(0, "TRAIL HELP");
        L(1, "Read .kit with cat.");
        L(2, "cd .. goes up.");
        if(r->progress < r->length)
        {
            Step* step = &r->trail[r->progress];
            if(r->hints)
                L(3, "Read /%s/note", r->fs[step->folder].name);
            if(r->hints > 1)
                L(4, "Look for %.12s", r->fs[step->lock].name);
            L(7, "A:Hint     B:Back");
        }
        else
            L(4, "Submit your flag");
        return;
    }
    if(r->screen == TYPE_ARG)
    {
        unsigned file = r->focus[BROWSE];
        L(0, "%s", r->command == GREP ? "GREP WORD" : "TYPE OPTION");
        L(1, "%s", file == CAP ? "This folder" : r->fs[file].name);
        L(3, "%s %s_", r->command == DECODE ? "base64" : verbs[r->command],
          r->input);
        L(4, "Up/Down       [ %c ]", alphabet(r)[r->letter]);
        L(6, "Left:Erase  Right:Add");
        L(7, "A:Run          B:Back");
        return;
    }
    if(r->screen == READING || r->screen == RECALL)
    {
        const Result* o = output(r);
        L(0, "%.21s", o->command);
        for(unsigned i = 0; i < ROWS && i + r->scroll < o->count; i++)
            memcpy(u->lines[i + 1], o->body[i + r->scroll], 22);
        if(o->count > ROWS)
            L(6, "Up/down  %u-%u/%u", r->scroll + 1, r->scroll + ROWS,
              o->count);
        else
            L(6, "Trail %u/%u", r->progress, r->length);
        L(7, "%s",
          r->screen == READING ? "A:Files        B:Back" : "A:Notebook B:Back");
        return;
    }
    uint8_t ids[MENU_CAP];
    unsigned n     = options(r, ids);
    unsigned first = r->cursor > 4 ? r->cursor - 4 : 0;
    if(r->screen == TOOLS)
        first = r->cursor > 5 ? r->cursor - 5 : 0;
    if(r->screen == BROWSE)
    {
        L(6, "Folder %s  %u/%u", r->fs[r->cwd].name, r->cursor + 1, n);
        for(unsigned i = first; i < n && i < first + 5; i++)
        {
            unsigned id      = ids[i];
            const char* name = id == OPEN_NOTEBOOK ? "Notebook"
                               : id == CAP         ? "This folder"
                               : !id               ? "Parent folder"
                                                   : r->fs[id].name;
            bool dir = id && id < CAP &&
                       (r->fs[id].type == DIR || r->fs[id].type == LOCKED);
            L(i + 1 - first, "%c %s%s", i == r->cursor ? '>' : ' ', name,
              dir ? "/" : "");
        }
        unsigned id = ids[r->cursor];
        L(0, "%s",
          id == OPEN_NOTEBOOK ? "Open notebook"
          : !id               ? "cd .."
                              : "SELECT FILE / FOLDER");
        L(7, "%s",
          !id || id == OPEN_NOTEBOOK ? "A:Open         B:Back"
                                     : "A:Commands     B:Back");
        return;
    }
    static const char* const headers[] = {
        "NOTEBOOK", "COMMANDS",   "GREP PATTERN", "OPTIONS",
        "TOOLS",    "DISCOVERED", "FINDINGS",     "HISTORY"};
    L(0, "%s %u/%u", headers[r->screen], n ? r->cursor + 1 : 0, n);
    if(r->screen != DESK && r->screen != NOTES)
        L(1, "Folder %s", r->fs[r->cwd].name);
    if(r->screen == DESK)
    {
        L(0, "NOTEBOOK    %u/%u", r->progress, r->length);
        L(7, "%s",
          r->cwd ? "A:Open        B:Files"
          : !(r->found & ENTRY_BIT(1)) && !u->story_only
              ? "Read start.txt"
              : "A:Open        B:Leave");
    }
    if(r->screen == NOTES)
    {
        if(!n)
        {
            L(0, "FINDINGS");
            L(3, "Read start.txt");
            L(4, "to begin your log.");
            return;
        }
        const Entry* e = &r->fs[r->journal[n - 1 - r->cursor]];
        if(e->stage > MAX_STEPS)
            L(1, "Story");
        else
            L(1, "%s/%s", e->parent ? r->fs[e->parent].name : "", e->name);
        unsigned row = 2;
        for(unsigned i = 0; i < CONTENT && e->text[i][0] && row < 7; i++)
        {
            if(e->type == NOISY && !strstr(e->text[i], filters[e->tag]))
                continue;
            memcpy(u->lines[row++], e->text[i], 22);
        }
        L(7, "Up/Down:Log    B:Back");
        if(!r->number_count)
            return;
        unsigned col = 0;
        for(unsigned i = 0; i < r->number_count; i++)
        {
            const Number* f = &r->numbers[i];
            col += snprintf(u->lines[1] + col, 22 - col, "%c:%02u ",
                            f->part == 4   ? '!'
                            : f->part == 1 ? 'A'
                                           : 'B',
                            f->value);
        }
        return;
    }
    bool selecting =
        r->screen == TOOLS || r->screen == TARGET || r->screen == FILTER;
    int suggestion = -1;
    if(selecting && n)
    {
        unsigned file = r->focus[BROWSE];
        if(r->screen == TOOLS && r->noob)
        {
            suggestion = required(r, file);
            if(!red_has(r, suggestion))
                L(0, "Need %s", verbs[suggestion]);
            else
            {
                for(unsigned i = 0; i < n; ++i)
                    if(ids[i] == suggestion && (i < first || i >= first + 6))
                        L(0, "COMMANDS  %s %s", i < first ? "Up" : "Dn",
                          verbs[suggestion]);
            }
        }
        Line preview;
        command_text(r, ids[r->cursor], preview);
        if(strlen(preview) <= 19)
            L(7, "$ %.19s", preview);
        else if(strlen(preview) == 20)
            L(7, "$%.20s", preview);
        else
            L(7, "%.21s", preview);
    }
    if(r->screen == KIT_LIST)
        L(7, "A:Read      B:Back");
    if(!n)
        L(3, "No entries yet");
    unsigned start = r->screen == TOOLS || r->screen == DESK ? 1 : 2;
    unsigned rows  = r->screen == TOOLS ? 6 : 5;
    for(unsigned i = first; i < n && i < first + rows; i++)
    {
        Line text;
        if(r->screen == TOOLS)
            command_text(r, ids[i], text);
        else
            label(r, ids[i], text);
        const char* mark = ids[i] == suggestion ? " <-" : "";
        unsigned width   = 20 - strlen(mark);
        if(strlen(text) > width)
        {
            text[width - 1] = '~';
            text[width]     = 0;
        }
        char* row = u->lines[start + i - first];
        row[0]    = r->cursor == i ? '>' : ' ';
        memcpy(row + 1, text, strlen(text));
        strcpy(row + 1 + strlen(text), mark);
    }
}
