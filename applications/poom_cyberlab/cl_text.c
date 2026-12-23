// SPDX-License-Identifier: MIT
// The unknown contact's lines: the brief, nudges and sign-off.
#include "cl.h"
#include <string.h>

static unsigned say(ClLine* out, unsigned at, unsigned max, const char* text)
{
    return at + cl_wrap(text, "?: ", "   ", out + at, max - at);
}

unsigned cl_brief(const ClWorld* w, ClLine* out, unsigned max)
{
    char buf[96];
    unsigned n = 0;
    cl_copy(out[n++], sizeof out[0], "> Link established");
    cl_copy(out[n++], sizeof out[0], "> 1 new message");
    if(w->category == CAT_FORENSICS)
    {
        cl_copy(buf, sizeof buf, "This laptop was seized from ");
        cl_cat(buf, sizeof buf, w->box[0].user);
        cl_cat(buf, sizeof buf, ". They hit ");
        cl_cat(buf, sizeof buf, cl_theme_org(w));
        cl_cat(buf, sizeof buf, ".");
        n = say(out, n, max, buf);
        n = say(out, n, max, "Work out what they took.");
        static const char* const ftail[LEVELS] = {
            "Start with ls, then cat start.txt.",
            "Files lie about what they are.",
            "Some files are broken on purpose.",
            "Traffic and deleted files talk.",
            "Peel every layer. No hand-holding."};
        return say(out, n, max, ftail[w->level]);
    }
    cl_copy(buf, sizeof buf, "You're in. This box belongs to ");
    cl_cat(buf, sizeof buf, cl_theme_org(w));
    cl_cat(buf, sizeof buf, ".");
    n = say(out, n, max, buf);
    cl_copy(buf, sizeof buf, "Find their ");
    cl_cat(buf, sizeof buf, cl_theme_target(w));
    cl_cat(buf, sizeof buf, ".");
    n = say(out, n, max, buf);
    static const char* const tail[LEVELS] = {
        "Start with ls, then cat start.txt.",
        "You'll need tools. Kits are lying around.",
        "They're careful. Read everything.",
        "You're on your own after this.",
        "Scan what you find. No hand-holding."};
    n = say(out, n, max, tail[w->level]);
    return n;
}

static void path_of(const ClWorld* w, unsigned node, char* buf, unsigned size)
{
    cl_path(w, node, buf, size);
}

// What to do next, plainly (Noob, Beginner) or vaguely (Intermediate).
static void advice(const ClWorld* w,
                   const ClPlay* p,
                   bool exact,
                   char* buf,
                   unsigned size)
{
    char path[48];
    buf[0] = 0;
    if(p->progress >= w->nsteps)
    {
        const ClNode* t = &w->node[w->target];
        if(w->target_unlock != NONE && !((p->unlocks >> w->target_unlock) & 1u))
        {
            unsigned k = w->kit_of[w->target_unlock];
            cl_copy(buf, size, exact ? "Grab " : "You still need a tool.");
            if(exact && k != NONE)
            {
                cl_cat(buf, size, w->node[k].name);
                cl_cat(buf, size, " in ");
                path_of(w, w->node[k].parent, path, sizeof path);
                cl_cat(buf, size, path);
            }
            return;
        }
        if(w->target_kind == T_ENC && !((p->unlocks >> U_GCC) & 1u))
        {
            cl_copy(buf, size, "Find the gcc kit.");
            return;
        }
        if(p->box != t->box)
        {
            cl_copy(buf, size, "It's on ");
            cl_cat(buf, size, w->box[t->box].host);
            cl_cat(buf, size, exact ? ". Use ssh or exit." : ".");
            return;
        }
        path_of(w, w->target_kind == T_GIT ? w->target : t->parent, path,
                sizeof path);
        static const char* const how[] = {
            "cat it",           "exiftool it",      "strings it",
            "unzip it, then cat", "base64 -d it",   "git log, git show",
            "wget the decoder there, gcc, ./decoder", "sudo -l, sudo cat",
            "ls -a, then cat it"};
        if(!exact)
        {
            cl_copy(buf, size, "Decode the target.");
            return;
        }
        cl_copy(buf, size, w->target_kind == T_ENC && w->local_decoder
                               ? "gcc decoder.c, ./decoder"
                               : how[w->target_kind]);
        cl_cat(buf, size, " in ");
        cl_cat(buf, size, path);
        return;
    }
    const ClStep* s = &w->step[p->progress];
    if(s->unlock != NONE && !((p->unlocks >> s->unlock) & 1u))
    {
        unsigned k = w->kit_of[s->unlock];
        if(!exact || k == NONE)
        {
            cl_copy(buf, size, "You need a tool. Look for a kit.");
            return;
        }
        cl_copy(buf, size, "cat ");
        cl_cat(buf, size, w->node[k].name);
        cl_cat(buf, size, " in ");
        path_of(w, w->node[k].parent, path, sizeof path);
        cl_cat(buf, size, path);
        return;
    }
    if(s->box != p->box)
    {
        cl_copy(buf, size, exact ? "Use ssh with that login." : "Use that login.");
        return;
    }
    const char* name = s->node != NONE ? w->node[s->node].name : "";
    if(s->dir != NONE)
        path_of(w, s->dir, path, sizeof path);
    const char* label = s->res != NONE ? w->res[s->res].label : "";
    if(!exact)
    {
        static const char* const vague[STEP_KINDS] = {
            "You missed a note.",     "A login is lying around.",
            "Hidden files?",          "That log hides it.",
            "Binaries hold text.",    "Photos carry metadata.",
            "Unpack it.",             "Check that variable.",
            "Dates matter.",          "Pipe strings into grep.",
            "That's base64.",         "Other branches?",
            "Headers can talk.",      "Talk to the service.",
            "What may you sudo?",     "Download it.",
            "Scan that box.",         "Look that version up.",
            "Is it what it says?",    "Look at its first bytes.",
            "Something's inside it.", "Filter the traffic.",
            "Deleted isn't gone.",    "Get that file back."};
        cl_copy(buf, size, vague[s->kind]);
        return;
    }
    switch(s->kind)
    {
        case S_NOTE:
        case S_LOGIN:
            cl_copy(buf, size, "cat ");
            cl_cat(buf, size, name);
            cl_cat(buf, size, " in ");
            cl_cat(buf, size, path);
            break;
        case S_HIDDEN:
            cl_copy(buf, size, "ls -a in ");
            cl_cat(buf, size, path);
            break;
        case S_LOG:
            cl_copy(buf, size, "grep ");
            cl_cat(buf, size, label);
            cl_cat(buf, size, " ");
            cl_cat(buf, size, name);
            break;
        case S_BIN:
            cl_copy(buf, size, "strings ");
            cl_cat(buf, size, name);
            break;
        case S_IMG:
            cl_copy(buf, size, "exiftool ");
            cl_cat(buf, size, name);
            break;
        case S_ZIP:
            cl_copy(buf, size, "unzip ");
            cl_cat(buf, size, w->node[w->node[s->node].arg].name);
            cl_cat(buf, size, " in ");
            cl_cat(buf, size, path);
            break;
        case S_FTYPE:
            cl_copy(buf, size, "file ");
            cl_cat(buf, size, name);
            break;
        case S_HEADER:
            cl_copy(buf, size, "xxd -l 16 then xxd -r ");
            cl_cat(buf, size, name);
            break;
        case S_CARVE:
            cl_copy(buf, size, "binwalk -e ");
            cl_cat(buf, size, w->node[w->node[s->node].arg].name);
            cl_cat(buf, size, ", then cat ");
            cl_cat(buf, size, name);
            break;
        case S_PCAP:
        {
            static const char* const protos[] = {"dns", "http", "ftp", "smb"};
            cl_copy(buf, size, "tshark -r ");
            cl_cat(buf, size, name);
            cl_cat(buf, size, " -Y ");
            cl_cat(buf, size, protos[w->node[s->node].arg & 3]);
            break;
        }
        case S_FLS:
            cl_copy(buf, size, "fls ");
            cl_cat(buf, size, name);
            break;
        case S_ICAT:
            cl_copy(buf, size, "icat ");
            cl_cat(buf, size, name);
            cl_cat(buf, size, " ");
            cl_cat(buf, size, label);
            break;
        case S_VAR:
            cl_copy(buf, size, "echo ");
            cl_cat(buf, size, label);
            if(w->res[s->res].enc)
                cl_cat(buf, size, " | base64 -d");
            break;
        case S_NEWEST:
            cl_copy(buf, size, "ls -la shows dates.");
            break;
        case S_HUGE:
            cl_copy(buf, size, "strings ");
            cl_cat(buf, size, name);
            cl_cat(buf, size, " | grep ");
            cl_cat(buf, size, label);
            break;
        case S_B64:
            cl_copy(buf, size, "base64 -d ");
            cl_cat(buf, size, name);
            break;
        case S_GIT:
            cl_copy(buf, size, "git branch, then checkout dev");
            break;
        case S_CURL:
            cl_copy(buf, size, "curl -I ");
            cl_cat(buf, size, label);
            break;
        case S_NC:
            cl_copy(buf, size, "nc ");
            cl_cat(buf, size, label);
            break;
        case S_SUDO:
            cl_copy(buf, size, "sudo -l, then sudo cat");
            break;
        case S_WGET:
            cl_copy(buf, size, "wget ");
            cl_cat(buf, size, label);
            break;
        case S_SCAN:
            cl_copy(buf, size, "nmap ");
            cl_cat(buf, size, label);
            break;
        case S_EXPLOIT:
            cl_copy(buf, size, "searchsploit ");
            cl_cat(buf, size, label);
            break;
    }
}

unsigned cl_hint(const ClWorld* w, ClPlay* p, ClLine* out, unsigned max)
{
    char buf[96];
    if(p->won)
        return 0;
    if(p->target_seen && !p->target_told && w->category == CAT_GENERAL && w->level != LV_ADV &&
       w->level != LV_FSOC && w->level != LV_NOOB)
    {
        p->target_told = true;
        cl_copy(buf, sizeof buf, "That's the ");
        cl_cat(buf, sizeof buf, cl_theme_target(w));
        cl_cat(buf, sizeof buf, w->level == LV_BEGIN
                                    ? ". It's locked up. Find the tool."
                                    : ". Useless without the tool.");
        return say(out, 0, max, buf);
    }
    bool due = false, exact = true;
    switch(w->level)
    {
        case LV_NOOB:
            due = p->progressed || (p->since_progress && p->since_progress % 4 == 0);
            break;
        case LV_BEGIN:
            due = p->since_progress && p->since_progress % 8 == 0;
            break;
        case LV_INTER:
            due   = p->since_progress && p->since_progress % 14 == 0;
            exact = false;
            break;
        default:
            break;
    }
    if(!due)
        return 0;
    advice(w, p, exact, buf, sizeof buf);
    return buf[0] ? say(out, 0, max, buf) : 0;
}

unsigned cl_after_unlock(const ClWorld* w, const ClPlay* p, ClLine* out, unsigned max)
{
    static const char* const lines[UNLOCKS] = {
        "", "", "", "",
        "Now you can hop boxes.",
        "Nothing stays hidden now.",
        "Logs are noisy. grep cuts through.",
        "Binaries talk if you listen.",
        "Every photo has a story.",
        "Zips are just boxes.",
        "Variables hold secrets too.",
        "Dates tell you what's fresh.",
        "Chain commands together.",
        "Base64 is not a lock.",
        "Repos never forget.",
        "Servers say a lot in headers.",
        "Some ports just talk.",
        "Check what root lets you do.",
        "Source code is a recipe.",
        "Pull files down to you.",
        "Every open port is a door.",
        "Old versions have old holes.",
        "Names lie. Bytes don't.",
        "Every file starts with a signature.",
        "Files hide inside files.",
        "Every packet leaves a trail.",
        "Deleting a file just hides it."};
    (void)w;
    if(p->new_unlock >= UNLOCKS || !lines[p->new_unlock][0])
        return 0;
    return say(out, 0, max, lines[p->new_unlock]);
}

unsigned cl_win_lines(const ClWorld* w, ClLine* out, unsigned max)
{
    unsigned n = say(out, 0, max,
                     w->category == CAT_FORENSICS
                         ? "That's what they took. Case closed. I'll be in touch."
                         : "That's the one. Good work. I'll be in touch.");
    if(n < max)
        cl_copy(out[n++], sizeof out[0], "   - White Rabbit");
    return n;
}

// Where a paw print points when you're stuck: the entry in this folder to
// pick next (a file, or the folder on the way), ".." to go up, or NONE.
static unsigned want_node(const ClWorld* w, const ClPlay* p)
{
    unsigned want = NONE;
    if(p->progress < w->nsteps)
    {
        const ClStep* s = &w->step[p->progress];
        if(s->unlock != NONE && !((p->unlocks >> s->unlock) & 1u))
            return w->kit_of[s->unlock];
        if(s->node == NONE || s->dir == NONE)
            return NONE;
        want = s->node;
        if(s->kind == S_GIT && !w->repo.on_dev)
            want = w->repo.dir;
    }
    else
    {
        if(w->target_unlock != NONE && !((p->unlocks >> w->target_unlock) & 1u))
            return w->kit_of[w->target_unlock];
        if(w->target_kind == T_ENC && !((p->unlocks >> U_GCC) & 1u))
            return w->kit_of[U_GCC];
        want = w->target;
    }
    if(want != NONE && (w->node[want].flags & NF_PACKED))
        want = w->node[want].arg; // the zip it's in
    return want;
}

unsigned cl_paw(const ClWorld* w, const ClPlay* p)
{
    unsigned want = want_node(w, p);
    if(want == NONE || w->node[want].box != p->box)
        return NONE;
    unsigned cwd = p->cwd[p->box];
    // Walk up from the wanted entry until we reach this folder.
    unsigned at = want;
    while(w->node[at].parent != NONE)
    {
        if(w->node[at].parent == cwd)
            return (w->node[at].flags & NF_SEEN) ? at : NONE;
        at = w->node[at].parent;
    }
    return w->node[cwd].parent != NONE ? CL_PAW_UP : NONE;
}
