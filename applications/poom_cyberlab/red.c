// SPDX-License-Identifier: MIT
#include "red.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

const char* const verbs[] = {"ls",        "cd",      "cat",  "grep",  "file",
                             "base64 -d", "strings", "help", "shift", "ls -a"};
const char* const descriptions[] = {
    "List folder entries", "Enter a folder",      "Read plain text",
    "Find matching lines", "Check a file's type", "Decode Base64 text",
    "Read text in data",   "Read a tool guide",   "Undo Caesar shift",
    "Reveal hidden files"};
const char* const filters[] = {"RED", "ICE", "SUN"};
const char* const skills[]  = {"Hidden files", "Encoded files", "Binary data",
                               "Filtering",    "Split clues",   "Caesar shift"};
static const char* const kits[] = {
    NULL,         NULL,          NULL,       "grep.kit",  "file.kit",
    "base64.kit", "strings.kit", "help.kit", "shift.kit", "all.kit"};
static const char* const names[] = {
    "relay", "vault", "oak", "port", "mine", "dock", "mist", "lab",
    "ash",   "bay",   "den", "hill", "elm",  "sky",  "ice",  "arc"};
static const uint8_t needed[] = {ALL_FILES, DECODE, STRINGS, GREP, 0, SHIFT};
#define PUT(dst, ...) snprintf(dst, 22, __VA_ARGS__)
static unsigned pick(uint32_t* x, unsigned n)
{
    *x = *x * 1664525u + 1013904223u;
    return (*x >> 8) % n;
}
static unsigned add(Red* r, unsigned parent, const char* name, unsigned type)
{
    if(r->size >= CAP)
        return 0;
    unsigned i = r->size++;
    r->fs[i]   = (Entry) {.name = name, .parent = parent, .type = type};
    return i;
}
static unsigned kit(Red* r, unsigned dir, unsigned tool, unsigned stage)
{
    unsigned i     = add(r, dir, kits[tool], KIT);
    r->fs[i].kit   = tool;
    r->fs[i].stage = stage;
    return i;
}
static void reset_player(Red* r)
{
    memset((unsigned char*)r + offsetof(Red, log), 0,
           sizeof(*r) - offsetof(Red, log));
    r->tools = BASE_TOOLS;
}
bool red_has(const Red* r, unsigned tool)
{
    return tool <= ALL_FILES && (r->tools & (1u << tool));
}
unsigned red_commands(const Red* r, uint8_t* ids)
{
    unsigned count = 0;
    for(unsigned i = 0; i < COMMANDS; i++)
        if(red_has(r, i))
            ids[count++] = i;
    return count;
}

void red_start(Red* r,
               uint32_t seed,
               unsigned level,
               uint32_t now,
               unsigned mask)
{
    memset(r, 0, sizeof *r);
    if(level > 3)
        return;
    r->seed   = seed;
    r->manual = level >= 2;
    r->expert = level == 3;
    r->noob   = level == 0;
    r->tips   = !r->manual;
    r->skills = mask & ((1u << SKILLS) - 1);
    if(!r->skills)
        r->skills = ALL_SKILLS;
    r->length  = 2 + level;
    uint32_t x = seed ^ (r->skills * 0x61c88647u) ^ r->length;
    unsigned a = 10 + pick(&x, 90), b = 10 + pick(&x, 90);
    if(a == b)
        b = b == 99 ? 10 : b + 1;
    bool split =
        (r->skills & (1u << PAIR_SKILL)) && (r->skills == 16 || pick(&x, 2));
    r->reverse = r->manual && split && pick(&x, 2);
    r->answer  = r->reverse ? 100 * b + a : 100 * a + b;
    PUT(r->rule, "%s",
        split ? (r->reverse ? "B then A" : "A then B") : "Left then right");
    unsigned order[16];
    for(unsigned i = 0; i < 16; i++)
    {
        unsigned j = pick(&x, i + 1);
        order[i]   = order[j];
        order[j]   = i;
    }
    unsigned pool[SKILLS], n = 0;
    for(unsigned i = 0; i < SKILLS; i++)
        if(r->skills & (1u << i))
            pool[n++] = i;
    // Select the final lock first, then plant predecessor locks without repeats
    // until the selected skill pool is exhausted.
    unsigned left = n;
    for(int i = r->length - 1; i >= 0; i--)
    {
        if(!left)
            left = n;
        unsigned j = pick(&x, left), s = pool[j];
        pool[j]           = pool[--left];
        pool[left]        = s;
        r->trail[i].skill = s;
        if(s == PAIR_SKILL)
            split = true;
    }
    if(split && !r->reverse)
        PUT(r->rule, "A then B");
    unsigned early = pick(&x, r->length - 1);
    add(r, 0, "/", DIR);
    unsigned intro                   = add(r, 0, "start.txt", TEXT);
    unsigned dirs[2 * MAX_STEPS + 2] = {0};
    // Preserve the original four-step layout for existing seeds.
    unsigned side = r->expert ? 10 : 8;
    for(unsigned i = 0; i < 2 * r->length; i++)
        dirs[i] = add(r, 0, names[order[i]], DIR);
    dirs[side]     = add(r, 0, names[order[side]], DIR);
    dirs[side + 1] = add(r, 0, names[order[side + 1]], DIR);
    // Keep the side folders from occupying predictable menu positions.
    for(unsigned i = side; i <= side + 1; i++)
    {
        unsigned j = pick(&x, 2 * r->length), tmp = dirs[i];
        dirs[i] = dirs[j];
        dirs[j] = tmp;
    }
    if(r->expert)
    {
        for(unsigned i = 12; i < 15; ++i)
        {
            unsigned folder = add(r, 0, names[order[i]], DIR);
            unsigned note   = add(r, folder, "note", TEXT);
            PUT(r->fs[note].text[0], "Archive closed.");
        }
    }
    unsigned spare = add(r, dirs[side + 1], "note", TEXT);
    PUT(r->fs[spare].text[0], "Nothing here.");
    PUT(r->fs[spare].text[1], "Try cd ..");
    unsigned decoy    = add(r, dirs[side], "retired", TEXT);
    r->fs[decoy].part = 4;
    unsigned old      = 10 + pick(&x, 90);
    while(old == a || old == b)
        old = old == 99 ? 10 : old + 1;
    PUT(r->fs[decoy].text[0], "Expired: %02u", old);
    if(r->skills == ALL_SKILLS)
        kit(r, dirs[side], HELP, 0);
    // Shuffle the physical roles of the folders independently of their names.
    for(unsigned i = 2 * r->length - 1; i; i--)
    {
        unsigned j = pick(&x, i + 1), t = dirs[i];
        dirs[i] = dirs[j];
        dirs[j] = t;
    }
    for(unsigned i = 0; i < r->length; i++)
    {
        Step* s                = &r->trail[i];
        s->folder              = dirs[i];
        r->fs[s->folder].stage = i;
        s->guide               = add(r, s->folder, "note", TEXT);
    }
    // Non-trail shelves may contain old notes. They never grant progress.
    for(unsigned i = 0; i < r->length; i++)
    {
        unsigned shelf = dirs[r->length + i];
        unsigned count = r->manual ? 1 + pick(&x, 2) : pick(&x, 2);
        for(unsigned j = 0; j < count; j++)
        {
            Entry* d = &r->fs[add(r, shelf, j ? "archive" : "old.txt", TEXT)];
            PUT(d->text[0], "%s", j ? "Empty archive." : "Nothing here.");
            PUT(d->text[1], "Try cd ..");
        }
    }
    r->fs[intro].clue = true;
    Entry* first      = &r->fs[intro];
    PUT(first->text[0], "Go to %s/", r->fs[dirs[0]].name);
    PUT(first->text[1], "Read note there.");
    PUT(first->text[2], "cd .. goes up.");
    if(r->skills == ALL_SKILLS)
        PUT(first->text[4], "Help kit: /%s", r->fs[dirs[side]].name);
    // Build each pointer from its already allocated destination.
    for(int i = r->length - 1; i >= 0; i--)
    {
        Step* s        = &r->trail[i];
        unsigned skill = s->skill, tool = needed[skill];
        r->fs[s->guide].clue = true;
        Entry* guide         = &r->fs[s->guide];
        unsigned folder = s->folder, store = dirs[r->length + i];
        const char* path = r->fs[folder].name;
        unsigned type    = TEXT;
        const char* file = "copy.txt";
        bool photo       = skill == ENC_SKILL && pick(&x, 2);
        bool deep        = skill == HIDE_SKILL && pick(&x, 2);
        if(skill == HIDE_SKILL)
        {
            file = ".box";
            if(deep)
                folder = add(r, folder, "inbox", DIR);
        }
        if(skill == ENC_SKILL)
        {
            type = photo ? PHOTO : B64;
            file = photo ? "photo.jpg" : "mail.b64";
        }
        if(skill == SHIFT_SKILL)
        {
            type = CIPHER;
            file = "code.rot";
        }
        if(skill == BIN_SKILL)
        {
            type = BINARY;
            file = "firmware.bin";
        }
        if(skill == FILTER_SKILL)
        {
            type = NOISY;
            file = "events.log";
        }
        if(skill == PAIR_SKILL)
        {
            add(r, folder, "admin", LOCKED);
            PUT(guide->text[0], "admin/ is locked.");
            PUT(guide->text[1], "Copy left in /%s", r->fs[store].name);
            PUT(guide->text[2], "Read copy.txt");
            folder = store;
        }
        else
        {
            bool earlier = false;
            for(int j = 0; j < i; j++)
                if(needed[r->trail[j].skill] == tool)
                    earlier = true;
            if(!earlier)
            {
                bool bonus = i > 0 && pick(&x, 2) && !first->text[3][0];
                s->kit     = kit(r, store, tool, bonus ? 0 : i);
                if(bonus)
                    PUT(first->text[3], "Early kit: /%s", r->fs[store].name);
                PUT(guide->text[0], "Get kit in /%s", r->fs[store].name);
                PUT(guide->text[1], "%s", kits[tool]);
            }
            else
            {
                PUT(guide->text[0], "Reuse %s", verbs[tool]);
                PUT(guide->text[1], "Already in tools");
            }
            if(photo)
            {
                s->inspect = kit(r, store, FILE_TYPE, i);
                PUT(guide->text[0], "Kits in /%s", r->fs[store].name);
                PUT(guide->text[1], "%s",
                    earlier ? "file.kit" : "file.kit base64.kit");
                PUT(guide->text[2], "Names can lie.");
                PUT(guide->text[3], "Check with file");
                PUT(guide->text[4], "/%s/photo.jpg", path);
            }
            else if(skill == HIDE_SKILL)
            {
                PUT(guide->text[2], "Try ls -a in:");
                PUT(guide->text[3], "%s/%s", path,
                    deep ? "inbox/.box" : ".box");
            }
            else
            {
                PUT(guide->text[2], "Return to /%s", path);
                PUT(guide->text[3], "%s", file);
            }
        }
        s->lock       = add(r, folder, file, type);
        Entry* e      = &r->fs[s->lock];
        e->step       = i + 1;
        e->stage      = i;
        e->tag        = pick(&x, 3);
        unsigned line = 0;
        if(type == NOISY)
        {
            PUT(guide->text[4], "Only %s lines matter", filters[e->tag]);
            for(unsigned j = 0; j < CONTENT; j++)
                PUT(e->text[j], "%s heartbeat",
                    filters[(e->tag + 1 + j % 2) % 3]);
            line = 5 + pick(&x, 4);
        }
        const char* prefix = type == NOISY ? filters[e->tag] : "";
        const char* space  = type == NOISY ? " " : "";
        if(i == r->length - 1)
        {
            e->part = split ? 2 : 3;
            if(split)
                PUT(e->text[line], "%s%sB: %02u", prefix, space, b);
            else
                PUT(e->text[line], "%s%sL:%02u R:%02u", prefix, space, a, b);
        }
        else
        {
            PUT(e->text[line], "%s%s/%s/note", prefix, space,
                r->fs[dirs[i + 1]].name);
            if(split && i == (int)early)
            {
                e->part = 1;
                PUT(e->text[line + 1], "%s%sA: %02u", prefix, space, a);
            }
        }
    }
    if(!first->text[3][0] && first->text[4][0])
    {
        memcpy(first->text[3], first->text[4], 22);
        first->text[4][0] = 0;
    }
    reset_player(r);
    r->started = now;
}

// A program case requires identification before reading embedded text.
void red_programs(Red* r, const char* fact)
{
    for(unsigned i = 0; i < r->length; i++)
    {
        Step* s  = &r->trail[i];
        Entry* e = &r->fs[s->lock];
        if(e->type != BINARY)
            continue;
        e->inspect = true;
        e->name    = "kiosk.app";
        Entry* g   = &r->fs[s->guide];
        if(s->kit)
        {
            s->inspect = kit(r, r->fs[s->kit].parent, FILE_TYPE, i);
            PUT(g->text[1], "file.kit strings.kit");
        }
        PUT(g->text[3], "file kiosk.app");
        PUT(g->text[4], "Then use strings");
        if(i + 1 == r->length)
            PUT(e->text[1], "%s", fact);
    }
}

void red_line(const Red* r,
              unsigned c,
              unsigned id,
              unsigned filter,
              unsigned listing,
              Line out)
{
    if(c == LS)
        PUT(out, "%s%s%s", id ? "ls -a" : "ls", listing ? " " : "",
            listing ? r->fs[listing].name : "");
    else if(c == HELP)
        PUT(out, "help %s", verbs[id]);
    else if(c == CD && !id)
        PUT(out, "cd ..");
    else
    {
        const char* name = id == CAP ? "." : r->fs[id].name;
        if(c == GREP)
        {
            int used = PUT(out, "grep %.8s ",
                           filter == 3 ? r->input : filters[filter]);
            snprintf(out + used, 22 - used, "%s", name);
        }
        else
            PUT(out, "%s %.12s", verbs[c], name);
    }
}
static bool fail(const Red* r, Result* o, const char* msg, const char* tip)
{
    PUT(o->body[0], "%s", msg);
    o->count = 1;
    if(r->tips)
    {
        PUT(o->body[1], "%s", tip);
        o->count++;
    }
    return false;
}
static void record(Red* r, unsigned part, const char* line)
{
    const char* p = strchr(line, ':');
    if(!p)
        return;
    ++p;
    while(*p == ' ')
        ++p;
    if(*p < '1' || *p > '9' || p[1] < '0' || p[1] > '9')
        return;
    unsigned v = 10 * (p[0] - '0') + p[1] - '0';
    for(unsigned j = 0; j < r->number_count; j++)
        if(r->numbers[j].part == part)
            return;
    if(r->number_count >= 3)
        return;
    r->numbers[r->number_count++] = (Number) {v, part};
    if(!r->manual && part <= 2)
        r->selected[part - 1] = r->number_count;
}
static void remember(Red* r, unsigned id)
{
    const Entry* e = &r->fs[id];
    if((r->found & ENTRY_BIT(id)) || !(e->clue || e->step))
        return;
    r->journal[r->entries++] = id;
    r->found |= ENTRY_BIT(id);
}
static Result* new_output(Red* r)
{
    memmove(r->log + 1, r->log, (LOG_SIZE - 1) * sizeof(Result));
    Result* o = r->log;
    memset(o, 0, sizeof *o);
    if(r->saved < LOG_SIZE)
        r->saved++;
    return o;
}

// Only interpret the selected simulated command. Input never leaves the game.
bool red_typed(Red* r, unsigned file)
{
    if(!r->expert || !red_has(r, r->command) || !file || file > CAP ||
       (file != CAP && (file >= r->size || !(r->known & ENTRY_BIT(file)) ||
                        r->fs[file].parent != r->cwd)))
        return false;
    r->arg    = file;
    r->filter = 0;
    if(r->command == GREP && r->input[0])
    {
        while(r->filter < 3 && strcmp(filters[r->filter], r->input))
            r->filter++;
        return red_execute(r);
    }
    if(r->command == LS &&
       (!r->input[0] || (!strcmp(r->input, "-a") && red_has(r, ALL_FILES))))
    {
        r->arg = r->input[0] != 0;
        return red_execute_at(r, file == CAP ? 0 : file);
    }
    if(r->command == DECODE && !strcmp(r->input, "-d"))
        return red_execute(r);
    Result* o        = new_output(r);
    const char* name = file == CAP ? "." : r->fs[file].name;
    int used =
        PUT(o->command, "%.6s %.8s ",
            r->command == DECODE ? "base64" : verbs[r->command], r->input);
    snprintf(o->command + used, 22 - used, "%s", name);
    return fail(r, o, r->command == GREP ? "Missing pattern" : "Invalid option",
                "");
}

bool red_execute(Red* r)
{
    return red_execute_at(r, 0);
}

bool red_execute_at(Red* r, unsigned listing)
{
    unsigned c = r->command, id = r->arg;
    if(c >= COMMANDS || !red_has(r, c) ||
       (c == LS && (id > 1 || (id && !red_has(r, ALL_FILES)))) ||
       (c == HELP && !red_has(r, id)) || (c == GREP && r->filter > 3))
        return false;
    unsigned target = c == LS ? listing : id;
    if(c != HELP && !(c == LS && !listing) && !(c == CD && !id) &&
       !(c != LS && id == CAP) &&
       (!target || target >= r->size || !(r->known & ENTRY_BIT(target)) ||
        r->fs[target].parent != r->cwd))
        return false;
    Result* o = new_output(r);
    red_line(r, c, id, r->filter, listing, o->command);
    if(c == LS)
    {
        unsigned folder       = listing ? listing : r->cwd;
        const Entry* selected = &r->fs[folder];
        if(selected->type == LOCKED)
            return fail(r, o, "Permission denied", "Look for a copy");
        if(selected->type != DIR)
        {
            PUT(o->body[0], "%s", selected->name);
            o->count = 1;
            return true;
        }
        for(unsigned i = 1; i < r->size; i++)
        {
            const Entry* e = &r->fs[i];
            if(e->parent != folder || (!id && *e->name == '.') ||
               e->stage > r->progress)
                continue;
            r->known |= ENTRY_BIT(i);
            if(o->count < MAX_LINES)
            {
                PUT(o->body[o->count], "%s%s", e->name,
                    e->type == DIR || e->type == LOCKED ? "/" : "");
                o->count++;
            }
        }
        if(!o->count)
        {
            PUT(o->body[0], "No visible entries");
            o->count = 1;
        }
        return true;
    }
    if(c == HELP)
    {
        PUT(o->body[0], "%s", descriptions[id]);
        o->count = 1;
        return true;
    }
    if(id == CAP)
    {
        if(c != CD && c != FILE_TYPE)
            return fail(r, o, "Is a directory", "Select a file");
        PUT(o->body[0], "%s", c == CD ? "Already here" : "directory");
        o->count = 1;
        return true;
    }
    Entry* e = &r->fs[id];
    if(e->type == LOCKED)
        return fail(r, o, "Permission denied", "Look for a copy");
    if(c == CD)
    {
        if(e->type != DIR)
            return fail(r, o, "Not a directory", "Use cd on folders");
        r->cwd = id ? id : r->fs[r->cwd].parent;
        PUT(o->body[0], "Now in %s", r->fs[r->cwd].name);
        o->count = 1;
        return true;
    }
    if(c == FILE_TYPE)
    {
        const char* types[] = {"directory",   "ASCII text",  "Base64 text",
                               "Binary data", "Locked",      "Text log",
                               "Base64 text", "Caesar text", "Tool kit"};
        PUT(o->body[0], "%s", types[e->type]);
        o->count = 1;
        r->identified |= ENTRY_BIT(id);
        return true;
    }
    if(e->type == DIR)
        return fail(r, o, "Is a directory", "Enter it with cd");
    if(e->type == KIT)
    {
        if(c != CAT)
            return fail(r, o, "Tool kit", "Open with cat");
        if(!red_has(r, e->kit))
        {
            r->tools |= 1u << e->kit;
            r->unlock = e->kit;
        }
        PUT(o->body[0], "Installed: %s", verbs[e->kit]);
        o->count = 1;
        return true;
    }
    if(c == CAT && e->type == BINARY)
    {
        PUT(o->body[0], "#?~!%%..^@~#?");
        PUT(o->body[1], "Binary data");
        o->count      = 2;
        unsigned need = e->inspect && !(r->identified & ENTRY_BIT(id))
                            ? FILE_TYPE
                            : STRINGS;
        if(r->tips || (!r->expert && !red_has(r, need)))
        {
            PUT(o->body[2], "You need %s", verbs[need]);
            o->count++;
        }
        return false;
    }
    if(e->inspect && !(r->identified & ENTRY_BIT(id)))
        return fail(r, o, r->expert ? "Unknown format" : "Need file first",
                    "Identify the app");
    if(e->type == CIPHER && c != SHIFT)
        return fail(r, o, r->expert ? "Cipher text" : "Caesar: need shift",
                    "Read shift.kit");
    if(c == SHIFT && e->type != CIPHER)
        return fail(r, o, "Not a Caesar file", "Try cat instead");
    if(e->type == BINARY && c != STRINGS)
    {
        fail(r, o, "Binary data:", "You need strings");
        if(!r->expert && !red_has(r, STRINGS))
            o->count = 2;
        return false;
    }
    if(e->type == PHOTO && (c == CAT || !(r->identified & ENTRY_BIT(id))))
    {
        fail(r, o, "#?~!%..~?", "Check with file");
        if(!r->expert && !red_has(r, FILE_TYPE))
            o->count = 2;
        return false;
    }
    if((e->type == B64 || e->type == PHOTO) && c != DECODE)
    {
        fail(r, o, "Encoded data:", "You need base64 -d");
        if(!r->expert && !red_has(r, DECODE))
            o->count = 2;
        return false;
    }
    if(c == DECODE && e->type != B64 && e->type != PHOTO)
        return fail(r, o, "Invalid input", "Try cat instead");
    for(unsigned i = 0; i < CONTENT && e->text[i][0]; i++)
    {
        if(c == GREP &&
           !strstr(e->text[i], r->filter == 3 ? r->input : filters[r->filter]))
            continue;
        memcpy(o->body[o->count++], e->text[i], 22);
    }
    if(!o->count)
        return fail(r, o, "No matches", "Check the tag");
    if(e->type == NOISY && (c != GREP || r->filter != e->tag))
    {
        if(!r->expert && !red_has(r, GREP))
            PUT(o->body[0], "Noisy log: need grep");
        return true;
    }
    if(!e->step && c != CAT)
        return true;
    if(e->step && e->step == r->progress + 1)
        r->progress++;
    if(e->part)
    {
        for(unsigned j = 0; j < o->count; j++)
        {
            const char* p = o->body[j];
            if(e->part == 3)
            {
                const char* q = strstr(p, "R:");
                if(q)
                {
                    record(r, 1, p);
                    record(r, 2, q);
                }
            }
            else if(e->part == 4 || strstr(p, e->part == 1 ? "A:" : "B:"))
                record(r, e->part, p);
        }
    }
    remember(r, id);
    return true;
}

bool red_submit(const Red* r)
{
    if(r->progress != r->length)
        return false;
    unsigned a = r->selected[0], b = r->selected[1];
    return a && b && a <= r->number_count && b <= r->number_count &&
           100 * r->numbers[a - 1].value + r->numbers[b - 1].value == r->answer;
}

static bool run(Red* r, unsigned cmd, unsigned arg)
{
    r->command = cmd;
    r->arg     = arg;
    return red_execute(r);
}
static bool reach(Red* r, unsigned id)
{
    if(!id || id >= r->size)
        return false;
    while(r->cwd)
        if(!run(r, CD, 0))
            return false;
    unsigned depth = 0;
    uint8_t path[CAP];
    for(unsigned i = r->fs[id].parent; i; i = r->fs[i].parent)
        path[depth++] = i;
    while(depth)
    {
        if(!run(r, LS, 0) || !run(r, CD, path[--depth]))
            return false;
    }
    return run(r, LS, *r->fs[id].name == '.') && (r->known & ENTRY_BIT(id));
}
static bool read_entry(Red* r, unsigned id)
{
    return reach(r, id) && run(r, CAT, id);
}
static bool replay(Red* r)
{
    if(r->size < 2 || r->size > CAP || r->length < 2 || r->length > MAX_STEPS)
        return false;
    for(unsigned i = 1; i < r->size; i++)
    {
        Entry* e = &r->fs[i];
        if(!e->name || e->type > KIT || e->tag >= 3 || e->parent >= i ||
           r->fs[e->parent].type != DIR ||
           (e->type == KIT && (e->kit < CAT + 1 || e->kit > ALL_FILES)))
            return false;
    }
    if(!read_entry(r, 1) || r->trail[0].folder >= r->size ||
       !strstr(r->log[0].body[0], r->fs[r->trail[0].folder].name))
        return false;
    for(unsigned i = 0; i < r->length; i++)
    {
        Step* s = &r->trail[i];
        if(s->folder >= r->size || s->skill >= SKILLS ||
           !(r->skills & (1u << s->skill)) || !read_entry(r, s->guide))
            return false;
        if(s->kit && !read_entry(r, s->kit))
            return false;
        if(s->inspect && !read_entry(r, s->inspect))
            return false;
        if(!reach(r, s->lock))
            return false;
        Entry* e = &r->fs[s->lock];
        if((e->type == PHOTO || e->inspect) && !run(r, FILE_TYPE, s->lock))
            return false;
        r->filter    = e->tag;
        unsigned cmd = needed[s->skill];
        if(!run(r, cmd == ALL_FILES || !cmd ? CAT : cmd, s->lock) ||
           r->progress != i + 1)
            return false;
        if(i + 1 < r->length)
        {
            unsigned next = r->trail[i + 1].folder;
            if(next >= r->size || !strstr(r->log[0].body[0], r->fs[next].name))
                return false;
        }
    }
    if(r->manual)
    {
        r->selected[0] = r->reverse ? 2 : 1;
        r->selected[1] = r->reverse ? 1 : 2;
    }
    return red_submit(r);
}
bool red_validate(Red* r)
{
    uint32_t now = r->started;
    reset_player(r);
    bool ok = replay(r);
    reset_player(r);
    r->started = now;
    return ok;
}
