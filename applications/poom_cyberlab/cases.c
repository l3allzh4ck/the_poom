// SPDX-License-Identifier: MIT
#include "notebook.h"
#include <stdio.h>
#include <string.h>

#define LINE(i, ...) snprintf(u->lines[i], 22, __VA_ARGS__)
typedef struct
{
    const char *title, *short_name, *intro[2], *labels[5];
    unsigned count;
} Category;
static const Category catalog[] = {
    {"General Skills",
     "General Skills",
     {"The cafe till lost", "its closing report."},
     {"Hidden files", "Encoded files", "Binary data", "Filtering",
      "Split clues"},
     5},
    {"Forensics",
     "Forensics",
     {"A guest used a till.", "The ledger changed."},
     {"Binary data", "Hidden files", "Timelines"},
     3},
    {"Cryptography",
     "Cryptography",
     {"A courier left a", "sealed message."},
     {"Encoded files", "Caesar shift", "Hash checks"},
     3},
    {"Reverse Engineering",
     "Reverse Eng.",
     {"A mystery app runs", "on the museum kiosk."},
     {"File + strings"},
     1},
    {"Web Exploitation",
     "Web Exploit.",
     {"The ticket site has", "an unusual visitor."},
     {"Page source", "Cookies"},
     2},
    {"Binary Exploitation",
     "Binary Exploit.",
     {"The arcade went dark", "during name entry."},
     {"Input limits", "Crash reports"},
     2}};
static const char* skill_name(const Notebook* u, unsigned c, unsigned bit)
{
    if(u->blue && c == WEB)
        return bit ? "Response" : "Web logs";
    return catalog[c].labels[bit];
}
static unsigned available(const Notebook* u)
{
    return u->blue ? CATEGORY_COUNT - 1 : CATEGORY_COUNT;
}
static unsigned mask_for(const Notebook* u)
{
    return (1u << available(u)) - 1;
}
void setup_categories(Notebook* u)
{
    if(!u->categories)
    {
        u->categories = (1u << CATEGORY_COUNT) - 1;
        for(unsigned i = 0; i < CATEGORY_COUNT; i++)
            u->enabled[i] = (1u << catalog[i].count) - 1;
    }
    if(!(u->categories & mask_for(u)))
        u->categories |= 1;
    u->page = CATEGORIES;
    u->row  = available(u);
}

void category_key(Notebook* u, Key k)
{
    bool skills_page = u->page == PRACTICE;
    unsigned n = skills_page ? catalog[u->editing].count : available(u) + 1;
    if(k == UP || k == DOWN)
        u->row = (u->row + (k == UP ? n - 1 : 1)) % n;
    else if(k == BACK || k == PREV)
    {
        u->page = skills_page ? CATEGORIES : HOME;
        u->row  = skills_page ? u->editing : u->blue;
    }
    else if(!skills_page && u->row == available(u))
    {
        u->page = LEVEL;
        u->row  = 0;
    }
    else if(k == NEXT && !skills_page)
    {
        u->editing = u->row;
        u->page    = PRACTICE;
        u->row     = 0;
    }
    else if(k == ACCEPT)
    {
        uint8_t* bits = skills_page ? &u->enabled[u->editing] : &u->categories;
        unsigned visible = skills_page ? *bits : *bits & mask_for(u);
        if(visible == (1u << u->row))
            u->notice = "Keep one enabled";
        else
            *bits ^= 1u << u->row;
    }
}
void category_render(Notebook* u)
{
    bool edit      = u->page == PRACTICE;
    unsigned count = edit ? catalog[u->editing].count : available(u);
    unsigned bits  = edit ? u->enabled[u->editing] : u->categories;
    LINE(0, "%s",
         u->notice ? u->notice
         : edit    ? catalog[u->editing].title
                   : "CATEGORIES  > Skills");
    for(unsigned i = 0; i < count; i++)
        LINE(i + 1, "%c[%c] %s", u->row == i ? '>' : ' ',
             bits & (1u << i) ? 'x' : ' ',
             edit ? skill_name(u, u->editing, i) : catalog[i].short_name);
    if(edit)
        LINE(7, "A:Toggle       B:Done");
    else
        LINE(7, "%c Continue   A:Select", u->row == count ? '>' : ' ');
}

enum
{
    NONE,
    TIME_ORDER,
    CAESAR,
    HASH_CHECK,
    PROGRAM,
    SOURCE,
    COOKIE,
    TRAFFIC,
    RESPONSE,
    LIMIT,
    CRASH
};
typedef struct
{
    const char *fact, *detail, *hint, *right, *wrong, *why, *lesson;
} Scene;
// Each row is a self-contained observation in the fictional case.
static const Scene scenes[][5] = {
    [TIME_ORDER] = {{"09:03 ledger saved", "09:01 guest login",
                     "Which came first?", "Guest login", "Ledger saved",
                     "09:01 precedes 09:03.", "Login before save"},
                    {"Till A saved at 9:05", "Till B login at 9:04",
                     "Same incident?", "Need more evidence", "Yes, close times",
                     "Hosts differ here.", "Match time and host"},
                    {"08:10 Oak login", "08:12 Oak save", "Which came last?",
                     "Save", "Login", "08:12 follows 08:10.",
                     "Save after login"},
                    {"Till log: 12:10 UTC", "Shop log: 1pm local",
                     "Before sorting?", "Check time zones", "Sort as printed",
                     "Clocks may differ.", "Use one time zone"},
                    {"13:10 login", "13:12 print", "Which came first?", "Login",
                     "Print", "13:10 is earlier.", "Login before print"}},
    [CAESAR] = {{"BQQ shifted ahead 1", "A became B.", "Undo one letter.",
                 "APP", "CRR", "CRR shifts forward.", "BQQ back one is APP"},
                {"VKNN shifted ahead 2", "T became V.", "Undo two letters.",
                 "TILL", "VKNN", "Move each back two.", "VKNN back two: TILL"},
                {"DBU shifted ahead 1", "A became B.", "Undo one letter.",
                 "CAT", "DOG", "B back one is A.", "DBU back one is CAT"},
                {"EQFG shifted ahead 2", "C became E.", "Undo two letters.",
                 "CODE", "CAFE", "Q back two is O.", "EQFG back two: CODE"},
                {"DBGF shifted ahead 1", "B came from A.", "Undo one letter.",
                 "CAFE", "CAKE", "G back one is F.", "DBGF becomes CAFE"}},
    [HASH_CHECK] = {{"Seal expected: A71", "Copy A71, note B71",
                     "Which differs?", "Note", "Copy", "Copy matches A71.",
                     "Note hash differs"},
                    {"Old: 12F   New: 12E", "Both are 8 bytes.",
                     "Content identical?", "Different", "Same size, same",
                     "Size can stay equal.", "Hash change matters"},
                    {"Ledger: F1 then F1", "Notes: A3 then A2",
                     "Which changed?", "Notes", "Ledger", "F1 stayed the same.",
                     "Notes changed"},
                    {"Seal: D9 then D8", "No author listed",
                     "What can we prove?", "Content differs", "Who edited it",
                     "No identity in hash.", "Hash is not an ID"},
                    {"Expected: 7DA", "Copies: 7AD and 7DA", "Which differs?",
                     "7AD", "7DA", "Order matters.", "Compare digit order"}},
    [PROGRAM]    = {{"App text: print slip", "Queue: paper ready",
                     "Likely purpose?", "Ticket printer", "Music player",
                     "No audio clues here.", "Likely prints slips"},
                    {"Text: count visitors", "Screen: total 018",
                     "What fits both?", "Visitor counter", "Clock",
                     "018 is a count.", "Likely counts visits"},
                    {"Text: play bell", "Speaker ready", "What might it do?",
                     "Play audio", "Scan a pass", "No scanner clue.",
                     "Likely plays audio"},
                    {"Text: scan pass", "Reader ready", "What might it do?",
                     "Check tickets", "Count coins", "No coin clue.",
                     "Likely checks passes"},
                    {"Text: check clock", "Time zone: UTC", "Likely function?",
                     "Show time", "Sell tickets", "UTC is a time zone.",
                     "Likely shows time"}},
    [SOURCE] = {{"Page: Tickets", "Source: test banner", "Where is the note?",
                 "Page source", "Visible heading", "Heading says Tickets.",
                 "Source has test note"},
                {"Dev comment: draft", "Live title: Tickets",
                 "What is confirmed?", "Comment exists", "Site is offline",
                 "Draft is a comment.", "Comments can be old"},
                {"Comment: old price", "Ticket page: $5", "Current price?",
                 "$5", "Unknown old price", "Page shows $5.",
                 "Check displayed data"},
                {"Source: debug note", "Page: open today",
                 "Who can see source?", "Site visitors", "Only the author",
                 "Page code is public.", "Keep comments public"},
                {"Page: opening 8am", "Comment: old 9am", "Current opening?",
                 "8am", "9am", "9am is an old note.", "Check current page"}},
    [COOKIE] = {{"Cookie: role=guest", "Title: Staff Portal",
                 "Which role is shown?", "Guest", "Staff",
                 "Title is not a role.", "Cookie says guest"},
                {"Role label: staff", "Server: guest only",
                 "Who decides access?", "Server", "Page label",
                 "Labels only display.", "Server checks access"},
                {"Cookie: theme=dark", "Role: guest", "What is theme?",
                 "Display preference", "Account access",
                 "Theme affects colour.", "Theme sets display"},
                {"Cookie: cart=12", "Server: no session", "Proof of login?",
                 "No", "Yes, cart exists", "Cart is not identity.",
                 "Cart is not login"},
                {"Cookie: language=en", "Title: Bonjour", "Saved language?",
                 "English", "French", "en means English.", "Cookie stores en"}},
    [TRAFFIC]  = {{"300 logins in 60s", "All from node Birch",
                   "Which stands out?", "Login burst", "One image view",
                   "300 is the anomaly.", "Birch login burst"},
                  {"Oak: 1 login failed", "Ash: 95 failures",
                   "Review which first?", "Ash", "Oak", "Ash failed 95 times.",
                   "Review Ash failures"},
                  {"Pine: 90 images", "Pine: 1 login", "Login burst?", "No",
                   "Yes, 90 logins", "Those were images.", "Check event type"},
                  {"Ash: 50 fails/day", "Elm: 50 fails/min", "Higher rate?",
                   "Elm", "Equal rates", "Time windows differ.",
                   "Compare equal times"},
                  {"Oak: 1 visit/hour", "Elm: 30 visits/sec", "Higher rate?",
                   "Elm", "Oak", "Check units too.", "Compare event rates"}},
    [RESPONSE] = {{"300 failed logins", "One source in 60s",
                   "Safest first step?", "Limit login rate", "Shut all sites",
                   "Other sites are OK.", "Limit login rate"},
                  {"Login alert at noon", "Review due at 1pm",
                   "Keep what evidence?", "Timed log copy", "Delete all logs",
                   "Review needs records.", "Keep timed evidence"},
                  {"One user locked out", "Other users fine", "First response?",
                   "Review that account", "Disable everyone",
                   "Impact is local.", "Scope the response"},
                  {"After a rate limit", "Failures are down", "Next check?",
                   "Test normal logins", "Remove all records",
                   "Keep a review trail.", "Check normal use"},
                  {"Log disk nearly full", "Review pending",
                   "Protect evidence?", "Archive a copy", "Erase all logs",
                   "Review needs logs.", "Archive before purge"}},
    [LIMIT] = {{"Name limit: 8", "Crash at 20 letters", "Likely issue?",
                "Missing length test", "Screen brightness",
                "Length changed here.", "Check input length"},
               {"8 letters fit", "9 letters fail", "Safer behaviour?",
                "Explain the limit", "Ignore the limit", "More than 8 fails.",
                "Reject excess input"},
               {"Name limit: 8", "Blank name rejected", "What else matters?",
                "Minimum length", "Font colour", "Blank means no text.",
                "Check minimum too"},
               {"Name has 5 letters", "Limit is 8", "Over the limit?", "No",
                "Yes", "Five is below eight.", "5 fits inside 8"},
               {"Limit: 12 letters", "Entry: 12 letters", "Over the limit?",
                "No", "Yes", "12 is allowed.", "Boundary is valid"}},
    [CRASH] = {{"Crash while saving", "Name: 20 letters", "What helps review?",
                "Keep crash report", "Discard report", "Report has context.",
                "Keep crash context"},
               {"Crash after a name", "One report only", "What is certain?",
                "Program stopped", "Data was stolen", "No theft evidence.",
                "Crash alone is a clue"},
               {"Log: crash at 10:00", "Save at 10:01", "Earlier event?",
                "Crash", "Save", "10:00 came first.", "Crash came first"},
               {"Report: name field", "No file errors", "Where to review?",
                "Name handling", "File storage", "No storage clue.",
                "Review named field"},
               {"Report: 14:15 crash", "Session ended 14:16", "Last event?",
                "Session end", "Crash", "14:16 came later.",
                "Session ended later"}}};

static unsigned pick_bit(unsigned bits, uint32_t value)
{
    unsigned count = 0;
    for(unsigned b = bits; b; b &= b - 1)
        count++;
    unsigned index = value % count;
    for(unsigned i = 0;; i++)
        if((bits & (1u << i)) && !index--)
            return i;
}
static uint32_t mix(uint32_t v)
{
    v ^= v >> 16;
    v *= 0x7feb352du;
    v ^= v >> 15;
    v *= 0x846ca68bu;
    return v ^ (v >> 16);
}
static void next_scene(Notebook* u)
{
    uint32_t v = mix(u->lab.world.seed + 17u * u->scene);
    u->variant = (mix(u->lab.world.seed) + u->scene) % (u->scenes == 5 ? 5 : 4);
    u->answer  = (v >> 8) & 1;
    u->wrong   = false;
    u->row     = 0;
}
void prepare_case(Notebook* u)
{
    uint32_t v     = mix(u->lab.world.seed);
    u->category    = pick_bit(u->categories & mask_for(u), v);
    unsigned bits  = u->enabled[u->category];
    unsigned skill = pick_bit(bits, v >> 8);
    u->scene = u->story = u->practice = 0;
    u->records                        = false;
    switch(u->category)
    {
        case GENERAL:
            u->practice = bits;
            break;
        case FORENSICS:
            if(skill == 2 && u->blue)
                u->records = true;
            else
            {
                u->practice = ((bits & 1) ? 4 : 0) | ((bits & 2) ? 1 : 0);
                if(bits & 4)
                    u->story = TIME_ORDER;
            }
            break;
        case CRYPTO:
            if(bits & 1)
                u->practice = 2;
            if(bits & 2)
                u->practice |= 1u << SHIFT_SKILL;
            if(bits & 6)
                u->story =
                    pick_bit(bits & 6, v >> 12) == 1 ? CAESAR : HASH_CHECK;
            break;
        case REVERSE:
            u->practice = 4;
            u->story    = PROGRAM;
            break;
        case WEB:
            u->story = (u->blue ? TRAFFIC : SOURCE) + skill;
            break;
        case BINARY_STORY:
            u->story = LIMIT + skill;
            break;
    }
    u->story_only = !u->records && !u->practice;
    u->scenes     = !u->story ? 0 : u->story_only ? 2 + u->difficulty : 2;
    next_scene(u);
}

static unsigned pack(const Notebook* u)
{
    unsigned bits = 0;
    for(int i = CATEGORY_COUNT - 1; i >= 0; i--)
        bits = (bits << catalog[i].count) | u->enabled[i];
    return bits;
}
bool replay_case(Notebook* u, const char* code)
{
    char team, level, tail;
    unsigned cats, bits, seed;
    if(sscanf(code, "%c%c%2x-%4x-%8x%c", &team, &level, &cats, &bits, &seed,
              &tail) != 5 ||
       (team != 'R' && team != 'B') || !strchr("NBIA", level) || !cats ||
       cats >= 64 || (team == 'B' && !(cats & 31)) || bits >> 16)
        return false;

    uint8_t enabled[CATEGORY_COUNT];
    for(unsigned i = 0; i < CATEGORY_COUNT; i++)
    {
        enabled[i] = bits & ((1u << catalog[i].count) - 1);
        bits >>= catalog[i].count;
        if(!enabled[i])
            return false;
    }
    memset(u, 0, sizeof *u);
    u->seed       = seed;
    u->categories = cats;
    memcpy(u->enabled, enabled, sizeof enabled);
    u->blue = team == 'B';
    u->page = LEVEL;
    u->row  = level == 'A' ? 3 : level == 'I' ? 2 : level == 'B';
    return press(u, ACCEPT) && u->page == BRIEF;
}
void case_brief(Notebook* u)
{
    const Category* c = &catalog[u->category];
    unsigned bits     = u->enabled[u->category];
    LINE(0, "%c%c%02X-%04X-%08X", u->blue ? 'B' : 'R', "NBIA"[u->difficulty],
         u->categories, pack(u), (unsigned)u->lab.world.seed);
    LINE(1, "%s", c->title);
    if(!(bits & (bits - 1)))
        LINE(2, "Focus: %s", skill_name(u, u->category, pick_bit(bits, 0)));
    else
        LINE(2, "%s", u->blue ? "Blue Team" : "Red Team");
    LINE(3, "%s", c->intro[0]);
    LINE(4, "%s", c->intro[1]);
    if(u->records)
    {
        LINE(5, "Pin guest write logs");
        LINE(6, "AUTH > ACL > AUDIT");
    }
    else if(u->story_only)
    {
        LINE(5, "Solve %u decisions", u->scenes);
        LINE(6, "Recover the flag");
    }
    else
    {
        LINE(5, "Read start.txt");
        LINE(6, "%s", u->red.rule);
    }
    LINE(7, "%s", u->scenes && !u->scene ? "A:Story" : "A:Notebook");
}
// Check that each reachable scene has distinct choices and a usable retry.
bool scenes_valid(const Notebook* u)
{
    if(!u->scenes)
        return !u->story;
    if(!u->story || u->story >= sizeof scenes / sizeof scenes[0] ||
       u->scenes > MAX_STEPS || u->red.size + u->scenes > CAP)
        return false;
    for(unsigned i = 0; i < u->scenes; ++i)
    {
        const Scene* s =
            &scenes[u->story][(u->variant + i) % (u->scenes == 5 ? 5 : 4)];
        if(!s->right || !s->wrong || !s->why || !s->lesson ||
           !strcmp(s->right, s->wrong) || strlen(s->right) > 19 ||
           strlen(s->wrong) > 19 || strlen(s->why) > 21 ||
           strlen(s->lesson) > 21)
            return false;
    }
    return true;
}
void specialize_case(Notebook* u)
{
    if(u->category == REVERSE || u->category == FORENSICS)
        red_programs(&u->red, u->category == REVERSE
                                  ? scenes[PROGRAM][(u->variant + 1) % 4].fact
                                  : "Audit trail saved");
}
static const Scene* current(const Notebook* u)
{
    return &scenes[u->story][u->variant];
}
void scene_render(Notebook* u)
{
    const Scene* s = current(u);
    LINE(0, "STORY %u/%u", u->scene + 1, u->scenes);
    if(u->wrong)
    {
        LINE(2, "%s", s->wrong);
        LINE(4, "%s", s->why);
        LINE(7, "A:Try again");
        return;
    }
    LINE(1, "%s", s->fact);
    LINE(2, "%s", s->detail);
    // Keep the question when its direction cannot be inferred from the options.
    if(u->noob || u->story != CAESAR)
        LINE(3, "%s", s->hint);
    if(u->difficulty >= 2)
        LINE(0, "ID %04X 12:16 %u/%u", (unsigned)u->lab.world.seed & 65535,
             u->scene + 1, u->scenes);
    if(u->noob)
    {
        static const char* const tips[] = {"",
                                           "Check clock and host",
                                           "Move letters back",
                                           "Compare every digit",
                                           "Look for a verb",
                                           "Read both versions",
                                           "Check who sets rules",
                                           "Check rates per min",
                                           "Reduce harm first",
                                           "Compare with limit",
                                           "Use only known facts"};
        LINE(6, "%s", tips[u->story]);
    }
    for(unsigned i = 0; i < 2; i++)
        LINE(4 + i, "%c %s", i == u->row ? '>' : ' ',
             i == u->answer ? s->right : s->wrong);
    LINE(7, "A:Select       B:Exit");
}
void scene_key(Notebook* u, Key k)
{
    if(u->wrong)
    {
        if(k == ACCEPT || k == BACK)
            u->wrong = false;
        return;
    }
    if(k == BACK)
    {
        u->resume = SCENE;
        u->page   = EXIT_GAME;
        return;
    }
    if(k == UP || k == DOWN)
        u->row ^= 1;
    if(k != ACCEPT)
        return;
    if(u->row != u->answer)
    {
        u->wrong = true;
        return;
    }
    Red* r = &u->red;
    if(r->size >= CAP || r->entries >= CAP)
    {
        u->page = ERROR_PAGE;
        return;
    }
    unsigned id = r->size++;
    Entry* e    = &r->fs[id];
    e->name     = "story";
    e->stage    = MAX_STEPS + 1;
    snprintf(e->text[0], 22, "%s", current(u)->lesson);
    r->journal[r->entries++] = id;
    ++u->scene;
    if(u->story_only)
    {
        r->progress++;
        if(u->scene == 1 || u->scene == u->scenes)
        {
            unsigned half    = u->scene == 1 ? 0 : 1;
            unsigned value   = half ? r->answer % 100 : r->answer / 100;
            r->numbers[half] = (Number) {value, half + 1};
            r->number_count++;
            if(!r->manual)
                r->selected[half] = half + 1;
            snprintf(e->text[1], 22, "%c: %02u", 'A' + half, value);
        }
    }
    if(u->scene == u->scenes)
    {
        if(u->story_only)
        {
            r->screen = CODE;
            u->page   = BOOK;
        }
        else
        {
            r->elapsed          = u->now - r->started;
            u->lab.notes.solved = true;
            u->page             = WON;
        }
    }
    else
    {
        next_scene(u);
        if(!u->story_only)
            u->page = BOOK;
    }
}
