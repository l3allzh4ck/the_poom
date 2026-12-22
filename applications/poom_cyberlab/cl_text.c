// SPDX-License-Identifier: MIT
// The unknown contact's lines: the brief, nudges and sign-off.
#include "cl.h"
#include <string.h>

static const char* const orgs[] = {"Halcyon Freight", "Orrin Labs",
                                   "Vantor Grain", "Kestrel Air",
                                   "Brightwell Toys"};
static const char* const targets[] = {"manifest", "formula", "ledger",
                                      "roster", "blueprint"};

static unsigned say(ClLine* out, unsigned at, unsigned max, const char* text)
{
    return at + cl_wrap(text, "?: ", "   ", out + at, max - at);
}

unsigned cl_brief(const ClWorld* w, ClLine* out, unsigned max)
{
    char buf[96];
    unsigned n = 0;
    cl_copy(out[n++], sizeof out[0], "> link established");
    cl_copy(out[n++], sizeof out[0], "> 1 new message");
    cl_copy(buf, sizeof buf, "you're in. this box belongs to ");
    cl_cat(buf, sizeof buf, orgs[w->theme]);
    cl_cat(buf, sizeof buf, ".");
    n = say(out, n, max, buf);
    cl_copy(buf, sizeof buf, "find their ");
    cl_cat(buf, sizeof buf, targets[w->theme]);
    cl_cat(buf, sizeof buf, ".");
    n = say(out, n, max, buf);
    static const char* const tail[LEVELS] = {
        "start with ls, then cat start.txt.",
        "you'll need tools. kits are lying around.",
        "they're careful. read everything.",
        "you're on your own after this."};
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
            cl_copy(buf, size, exact ? "grab " : "you still need a tool");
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
            cl_copy(buf, size, "find the gcc kit");
            return;
        }
        if(p->box != t->box)
        {
            cl_copy(buf, size, "it's on ");
            cl_cat(buf, size, w->box[t->box].host);
            cl_cat(buf, size, exact ? ". ssh or exit" : ".");
            return;
        }
        path_of(w, w->target_kind == T_GIT ? w->target : t->parent, path,
                sizeof path);
        static const char* const how[] = {
            "cat it",           "exiftool it",      "strings it",
            "unzip it, then cat", "base64 -d it",   "git log, git show",
            "wget the decoder there, gcc, ./decoder", "sudo -l, sudo cat"};
        if(!exact)
        {
            cl_copy(buf, size, "decode the target.");
            return;
        }
        cl_copy(buf, size, how[w->target_kind]);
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
            cl_copy(buf, size, "you need a tool. look for a kit.");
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
        cl_copy(buf, size, exact ? "ssh in with that login." : "use that login.");
        return;
    }
    const char* name = s->node != NONE ? w->node[s->node].name : "";
    if(s->dir != NONE)
        path_of(w, s->dir, path, sizeof path);
    const char* label = s->res != NONE ? w->res[s->res].label : "";
    if(!exact)
    {
        static const char* const vague[STEP_KINDS] = {
            "you missed a note.",     "a login is lying around.",
            "hidden files?",          "that log hides it.",
            "binaries hold text.",    "photos carry metadata.",
            "unpack it.",             "check that variable.",
            "dates matter.",          "pipe strings into grep.",
            "that's base64.",         "other branches?",
            "headers can talk.",      "talk to the service.",
            "what may you sudo?",     "download it."};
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
            cl_copy(buf, size, "unzip old.zip in ");
            cl_cat(buf, size, path);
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
            cl_copy(buf, size, "strings fw.bin | grep ");
            cl_cat(buf, size, label);
            break;
        case S_B64:
            cl_copy(buf, size, "base64 -d msg.b64");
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
    }
}

unsigned cl_hint(const ClWorld* w, ClPlay* p, ClLine* out, unsigned max)
{
    char buf[96];
    if(p->won)
        return 0;
    if(p->target_seen && !p->target_told && w->level != LV_ADV &&
       w->level != LV_NOOB)
    {
        p->target_told = true;
        cl_copy(buf, sizeof buf, "that's the ");
        cl_cat(buf, sizeof buf, targets[w->theme]);
        cl_cat(buf, sizeof buf, w->level == LV_BEGIN
                                    ? ". it's locked up. find the tool."
                                    : ". useless without the tool.");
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
        "now you can hop boxes.",
        "nothing stays hidden now.",
        "logs are noisy. grep cuts through.",
        "binaries talk if you listen.",
        "every photo has a story.",
        "zips are just boxes.",
        "variables hold secrets too.",
        "dates tell you what's fresh.",
        "chain commands together.",
        "base64 is not a lock.",
        "repos never forget.",
        "servers say a lot in headers.",
        "some ports just talk.",
        "check what root lets you do.",
        "source code is a recipe.",
        "pull files down to you."};
    (void)w;
    if(p->new_unlock >= UNLOCKS || !lines[p->new_unlock][0])
        return 0;
    return say(out, 0, max, lines[p->new_unlock]);
}

unsigned cl_win_lines(const ClWorld* w, ClLine* out, unsigned max)
{
    (void)w;
    return say(out, 0, max, "that's the one. good work. i'll be in touch.");
}
