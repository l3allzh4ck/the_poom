// SPDX-License-Identifier: MIT
#include "notebook.h"
#include <stdio.h>
#include <string.h>

// Each text block wraps to five 21-character lines.
typedef struct
{
    const char *name, *meaning, *example;
} Definition;
enum
{
    ACL = COMMANDS,
    AUDIT,
    AUTH,
    BINARY_FILE,
    DIRECTORY,
    EVIDENCE,
    FLAG,
    HASH,
    HIDDEN,
    HOST,
    LOG_ENTRY,
    PERMISSION,
    TIMELINE,
    FILE_DATA,
    NO_MATCH,
    TERMS
};
static const Definition terms[TERMS] = {
    [LS] = {"ls",
            "Lists the files and folders in your current directory. A slash "
            "marks a folder.",
            "ls shows visible names. Use ls -a to include names that start "
            "with a dot."},
    [CD] = {"cd",
            "Changes the current directory. This is like opening a folder on a "
            "computer.",
            "cd photos enters the photos folder. Use cd .. to go back up one "
            "level."},
    [CAT]  = {"cat", "Prints the contents of a text file so you can read it.",
              "cat memo shows the text in memo. If memo is a folder, use cd to "
              "enter it."},
    [GREP] = {"grep",
              "Shows only the lines of a file containing your chosen text. "
              "Letter case matters.",
              "grep RED list finds lines with RED in list. No matches means "
              "the text was absent."},
    [FILE_TYPE] = {"file",
                   "Identifies the kind of data stored in a file. A name alone "
                   "can be misleading.",
                   "file memo might show ASCII text. That means the file "
                   "contains readable characters."},
    [DECODE] = {"base64",
                "Base64 represents bytes as text. It is an encoding anyone can "
                "reverse.",
                "base64 -d memo decodes the text in memo. For example, SGk= "
                "becomes Hi."},
    [STRINGS] = {"strings",
                 "Shows readable text inside a file that may also contain "
                 "non-text bytes.",
                 "strings photo can show a caption inside a picture. Some "
                 "matches may be meaningless."},
    [SHIFT] = {"shift",
               "Moves letters back by a fixed number of places to read a "
               "Caesar cipher.",
               "When A became B, shift B back one place to get A. Z comes just "
               "before A."},
    [HELP]  = {"help",
               "Gives a short guide to a command. Hold A on a command for this "
               "longer explanation.",
               "help ls explains what ls does. Holding A pauses time and "
               "keeps your place."},
    [ACL] =
        {"Access list",
         "An access control list (ACL) says who may read or change a resource.",
         "Read access lets a user view a file. Write access lets them change "
         "it."},
    [AUDIT] = {"Audit",
               "An audit record tracks an action or change so it can be "
               "checked later.",
               "A file audit may show when a document changed. Look for other "
               "records at that time."},
    [AUTH]  = {"Authentication",
               "A check that someone is who they claim to be. AUTH logs record "
               "the result.",
               "An accepted login starts a session. It alone cannot tell you "
               "what the user did next."},
    [BINARY_FILE] = {"Binary file",
                     "A file that stores data such as an image or sound. Some "
                     "bytes may be unreadable.",
                     "A photo may include a short note. The strings command "
                     "shows readable fragments."},
    [DIRECTORY] = {"Directory",
                   "A folder that can hold files and other folders. The top "
                   "folder is called root.",
                   "A single / means root. In a listing, photos/ means photos "
                   "is a directory."},
    [EVIDENCE]  = {"Evidence",
                   "An observation that helps you check a claim. Keep track of "
                   "its source and time.",
                   "Pin a log entry with A. Select it again to unpin it. Pin "
                   "numbers show the order."},
    [FILE_DATA] = {"File",
                   "A named collection of data stored in a folder. Names alone "
                   "do not tell you the contents.",
                   "A file can hold text, a picture or encoded data. Use file "
                   "to check its type."},
    [NO_MATCH] = {"No matches",
                  "The search found no lines containing the selected text. The "
                  "file may still have data.",
                  "A search for ICE skips lines with only ice. Check the "
                  "spelling and letter case."},
    [FLAG] = {"Flag",
              "A hidden answer in a capture the flag (CTF) game. Submit it to "
              "complete a case.",
              "If a brief asks for two pairs in order, 12 followed by 34 makes "
              "1234."},
    [HASH] = {"Hash",
              "A fingerprint of data. Changing even one byte usually changes "
              "its hash.",
              "Different hashes mean the contents differ. The hash cannot "
              "identify who changed them."},
    [HIDDEN] = {"Hidden file",
                "A name starting with a dot is normally left out of directory "
                "listings.",
                "ls -a includes hidden entries such as .notes. Hidden files "
                "still have permissions."},
    [HOST] = {"Host",
              "A computer in the fictional lab. Each host has its own name and "
              "records.",
              "LAB-1 and LAB-2 are different machines. Check the host before "
              "linking events."},
    [LOG_ENTRY] = {"Log entry",
                   "A record of one event. It often includes a time, a source "
                   "and a result.",
                   "09:15 AUTH denied means a login failed at 09:15. It does "
                   "not prove a break-in."},
    [PERMISSION] =
        {"Permission",
         "A rule that allows or blocks an action such as reading a file.",
         "Permission denied means the current user lacks access. The file can "
         "still exist."},
    [TIMELINE] = {"Timeline",
                  "Events arranged by time to help explain what happened and "
                  "in which order.",
                  "Compare the times on pinned records. Two nearby events can "
                  "still be unrelated."}};
static const uint8_t index_order[TERMS] = {
    ACL,  AUDIT,     AUTH,       DECODE,    BINARY_FILE, CAT,
    CD,   DIRECTORY, EVIDENCE,   FILE_TYPE, FILE_DATA,   FLAG,
    GREP, HASH,      HELP,       HIDDEN,    HOST,        LOG_ENTRY,
    LS,   NO_MATCH,  PERMISSION, SHIFT,     STRINGS,     TIMELINE};

static int context(const Notebook* u)
{
    if(u->records)
    {
        if(u->page == REPORT)
            return TIMELINE;
        if(u->page != BOOK && u->page != DETAIL)
            return -1;
        unsigned i = u->page == DETAIL ? u->item : u->row;
        if(i >= u->lab.world.hosts * RECORDS)
            return i == u->lab.world.hosts * RECORDS ? EVIDENCE : -1;
        const unsigned kinds[] = {AUTH, ACL, AUDIT};
        return kinds[u->lab.world.records[i].kind];
    }
    if(u->page != BOOK)
        return -1;
    const Red* r = &u->red;
    switch(r->screen)
    {
        case BROWSE:
            return red_highlight(r) == 0 ? CD : -1;
        case READING:
            return r->command;
        case DESK:
            return !u->story_only && !r->manual && r->cursor == 0 ? LS : -1;
        case KIT_LIST:
        case TOOLS:
            return red_highlight(r) == ALL_FILES ? HIDDEN : red_highlight(r);
        case TARGET:
            if(r->command == HELP)
                return red_highlight(r);
            if(r->command == LS && r->cursor == 1)
                return HIDDEN;
            return r->command;
        case FILTER:
            return r->command;
        case NOTES:
            return r->entries ? FILE_DATA : -1;
        case FILES:
        {
            uint64_t mask = r->known;
            unsigned row  = 0;
            for(unsigned i = 1; i < r->size; i++)
            {
                if(!(mask & ENTRY_BIT(i)) || row++ != r->cursor)
                    continue;
                const Entry* e = &r->fs[i];
                if(e->type == DIR)
                    return DIRECTORY;
                if(e->name[0] == '.')
                    return HIDDEN;
                return FILE_DATA;
            }
            return -1;
        }
        case CODE:
            return FLAG;
        default:
            return -1;
    }
}

bool guide_key(Notebook* u, Key key)
{
    if(u->reading)
    {
        if(key == BACK)
        {
            u->reading = false;
            if(!u->index_open && !u->records)
                u->red.started += u->now - u->read_start;
        }
        else if(key != HOLD_A)
            u->leaf ^= 1;
        return true;
    }
    if(u->index_open)
    {
        if(key == BACK)
            u->index_open = false;
        else if(key == ACCEPT || key == HOLD_A)
        {
            u->term    = index_order[u->entry];
            u->leaf    = 0;
            u->reading = true;
        }
        else
        {
            int step = key == UP ? -1 : key == DOWN ? 1 : key == PREV ? -5 : 5;
            u->entry = (u->entry + TERMS + step) % TERMS;
        }
        return true;
    }
    if(key == HOLD_A)
    {
        int id = context(u);
        if(id >= 0)
        {
            u->reading    = true;
            u->leaf       = 0;
            u->term       = id;
            u->read_start = u->now;
        }
        return true;
    }
    return key == PREV || key == NEXT;
}

void guide_render(Notebook* u)
{
    if(!u->reading)
    {
        snprintf(u->lines[0], 22, "GLOSSARY       %02u/%u", u->entry + 1,
                 TERMS);
        unsigned first = u->entry > 4 ? u->entry - 4 : 0;
        for(unsigned i = first; i < first + 5; i++)
            snprintf(u->lines[1 + i - first], 22, "%c %s",
                     i == u->entry ? '>' : ' ', terms[index_order[i]].name);
        strcpy(u->lines[6], "< > Jump five");
        strcpy(u->lines[7], "A:Read        B:Back");
        return;
    }
    const Definition* d = &terms[u->term];
    snprintf(u->lines[0], 22, "%-16.16s %c/2", d->name, u->leaf ? '2' : '1');
    const char* p = u->leaf ? d->example : d->meaning;
    for(unsigned i = 1; *p && i <= 5; i++)
    {
        size_t n = strlen(p);
        if(n > 21)
        {
            n = 21;
            while(n && p[n] != ' ')
                --n;
            if(!n)
                n = 21;
        }
        memcpy(u->lines[i], p, n);
        p += n;
        while(*p == ' ')
            p++;
    }
    strcpy(u->lines[7], "< > Pages     B:Back");
}
