// SPDX-License-Identifier: MIT
// Test helper: plays a case to the end through the same option lists the
// player sees, so every step is proven reachable with the buttons.
#include "walk.h"
#include <stdio.h>
#include <string.h>

static ClLine out[OUT_LINES];

bool walk_pick(const ClWorld* w, const ClPlay* p, uint8_t* sel, unsigned slot, const char* label)
{
    const char* l[MAX_OPTIONS];
    unsigned n = cl_options(w, p, sel, slot, l, MAX_OPTIONS);
    for(unsigned i = 0; i < n && i < MAX_OPTIONS; i++)
        if(!strcmp(l[i], label))
        {
            sel[slot] = (uint8_t)i;
            return true;
        }
    return false;
}

// Runs "cmd arg arg" by picking each word in turn.
bool walk_do(Walker* k, const char* a, const char* b, const char* c, const char* d)
{
    uint8_t sel[MAX_SLOTS] = {0};
    const char* parts[4] = {a, b, c, d};
    for(unsigned s = 0; s < 4 && parts[s]; s++)
        if(!walk_pick(k->w, &k->p, sel, s, parts[s]))
        {
            if(k->verbose)
                fprintf(stderr, "missing %s in slot %u for %s\n", parts[s], s, a);
            k->failed = true;
            return false;
        }
    if(k->nrec < 200)
    {
        for(unsigned s = 0; s < 4; s++)
            cl_copy(k->rec[k->nrec][s], sizeof k->rec[0][0], parts[s] ? parts[s] : "\x01");
        k->nrec++;
    }
    unsigned n = cl_run(k->w, &k->p, sel, out, OUT_LINES);
    k->last = n;
    memcpy(k->out, out, sizeof out);
    k->steps++;
    if(k->verbose)
    {
        char t[64];
        cl_command_text(k->w, &k->p, sel, t, sizeof t);
        printf("$ %s %s %s %s\n", a, b ? b : "", c ? c : "", d ? d : "");
        for(unsigned i = 0; i < n; i++)
            printf("  %s\n", out[i]);
    }
    return true;
}

static void cd_to(Walker* k, unsigned dir)
{
    const ClWorld* w = k->w;
    if(k->p.cwd[k->p.box] == dir)
        return;
    if(k->use_paths)
    {
        char path[48];
        cl_path(w, dir, path, sizeof path);
        uint8_t sel[MAX_SLOTS] = {0};
        if(walk_pick(w, &k->p, sel, 0, "cd") && walk_pick(w, &k->p, sel, 1, path))
        {
            walk_do(k, "cd", path, NULL, NULL);
            return;
        }
    }
    unsigned chain[12], n = 0;
    unsigned at = dir;
    while(w->node[at].parent != NONE && n < 12)
    {
        chain[n++] = at;
        at         = w->node[at].parent;
    }
    walk_do(k, "cd", "/", NULL, NULL);
    while(n--)
    {
        walk_do(k, "ls", w->node[chain[n]].name[0] == '.' ? "-a" : "", NULL, NULL);
        walk_do(k, "cd", w->node[chain[n]].name, NULL, NULL);
    }
}

static void go(Walker* k, unsigned box, unsigned dir)
{
    const ClWorld* w = k->w;
    while(k->p.box != box)
    {
        bool back = false;
        for(unsigned i = 0; i < k->p.depth; i++)
            back |= k->p.stack[i] == box;
        if(back)
            walk_do(k, "exit", NULL, NULL, NULL);
        else if(!walk_do(k, "ssh", w->box[box].login, NULL, NULL))
            return;
    }
    if(dir != NONE)
        cd_to(k, dir);
}

static void look(Walker* k)
{
    bool a = (k->p.unlocks >> U_LSA) & 1u;
    walk_do(k, "ls", a ? "-a" : "", NULL, NULL);
}

static void kits(Walker* k, uint32_t need)
{
    const ClWorld* w = k->w;
    for(unsigned u = 0; u < UNLOCKS; u++)
        if((need >> u & 1u) && !((k->p.unlocks >> u) & 1u) && w->kit_of[u] != NONE)
        {
            const ClNode* n = &w->node[w->kit_of[u]];
            go(k, n->box, n->parent);
            look(k);
            walk_do(k, "cat", n->name, NULL, NULL);
        }
}

static uint32_t all_needs(const ClWorld* w, unsigned i)
{
    (void)w;
    (void)i;
    return 0xFFFFFu;
}

bool walk_solve(Walker* k)
{
    const ClWorld* w = k->w;
    for(unsigned i = 0; i < w->nsteps && !k->failed; i++)
    {
        const ClStep* s = &w->step[i];
        // Every kit placed before this step's place is fair game.
        uint32_t need = 0;
        for(unsigned u = 0; u < UNLOCKS; u++)
            if(w->kit_of[u] != NONE)
            {
                const ClNode* kn = &w->node[w->kit_of[u]];
                for(unsigned j = 0; j < i; j++)
                    if(w->step[j].dir == kn->parent)
                        need |= 1u << u;
                if(i == 0 && kn->parent == w->step[0].dir)
                    need |= 1u << u;
            }
        (void)all_needs;
        if(s->unlock != NONE)
            kits(k, need);
        if(s->dir != NONE)
        {
            go(k, s->box, s->dir);
            look(k);
        }
        const char* nm = s->node != NONE ? w->node[s->node].name : "";
        const char* lb = s->res != NONE ? w->res[s->res].label : "";
        switch(s->kind)
        {
            case S_NOTE:
            case S_LOGIN:
            case S_HIDDEN:
                walk_do(k, "cat", nm, NULL, NULL);
                break;
            case S_NEWEST:
                walk_do(k, "ls", "-la", NULL, NULL);
                walk_do(k, "cat", nm, NULL, NULL);
                break;
            case S_LOG:
                walk_do(k, "grep", lb, nm, NULL);
                break;
            case S_BIN:
                walk_do(k, "strings", nm, NULL, NULL);
                break;
            case S_IMG:
                walk_do(k, "exiftool", nm, NULL, NULL);
                break;
            case S_ZIP:
                walk_do(k, "unzip", w->node[w->node[s->node].arg].name, NULL, NULL);
                look(k);
                walk_do(k, "cat", nm, NULL, NULL);
                break;
            case S_FTYPE:
                walk_do(k, "file", nm, NULL, NULL);
                break;
            case S_HEADER:
                walk_do(k, "xxd", "-l 16", nm, NULL);
                walk_do(k, "xxd", "-r", nm, NULL);
                break;
            case S_CARVE:
                walk_do(k, "binwalk", "-e", w->node[w->node[s->node].arg].name, NULL);
                look(k);
                walk_do(k, "cat", nm, NULL, NULL);
                break;
            case S_PCAP:
            {
                static const char* const f[] = {"-Y dns", "-Y http", "-Y ftp", "-Y smb"};
                walk_do(k, "tshark -r", nm, f[w->node[s->node].arg & 3], NULL);
                break;
            }
            case S_FLS:
                walk_do(k, "fls", nm, NULL, NULL);
                break;
            case S_ICAT:
                walk_do(k, "icat", nm, lb, NULL);
                break;
            case S_VAR:
                if(w->res[s->res].enc)
                    walk_do(k, "echo", lb, "| base64 -d", NULL);
                else
                    walk_do(k, "echo", lb, NULL, NULL);
                break;
            case S_HUGE:
                walk_do(k, "strings", nm, "| grep", lb);
                break;
            case S_B64:
                walk_do(k, "base64 -d", nm, NULL, NULL);
                break;
            case S_GIT:
                walk_do(k, "cd", "wiki", NULL, NULL);
                walk_do(k, "git", "branch", NULL, NULL);
                walk_do(k, "git", "checkout", "dev", NULL);
                look(k);
                walk_do(k, "cat", nm, NULL, NULL);
                walk_do(k, "cd", "..", NULL, NULL);
                break;
            case S_CURL:
                walk_do(k, "curl -I", lb, NULL, NULL);
                break;
            case S_NC:
                walk_do(k, "nc", lb, NULL, NULL);
                break;
            case S_SCAN:
                walk_do(k, "nmap", lb, NULL, NULL);
                break;
            case S_EXPLOIT:
                walk_do(k, "searchsploit", lb, NULL, NULL);
                break;
            case S_SUDO:
                walk_do(k, "sudo", "-l", NULL, NULL);
                walk_do(k, "sudo", "cat", nm, NULL);
                break;
            case S_WGET:
                if(w->target_kind == T_ENC && i == w->nsteps - 1u)
                {
                    const ClNode* t = &w->node[w->target];
                    go(k, t->box, t->parent);
                }
                walk_do(k, "wget", lb, NULL, NULL);
                look(k);
                walk_do(k, "cat", nm, NULL, NULL);
                break;
        }
        if(k->p.progress < i + 1u)
        {
            if(k->verbose)
                fprintf(stderr, "step %u (%u) gave no progress\n", i, s->kind);
            k->failed = true;
        }
    }
    if(k->failed)
        return false;
    if(w->category == CAT_FORENSICS)
        return k->p.won;
    // The target: get its tool, then decode it.
    uint32_t tneed = 0;
    if(w->target_unlock != NONE)
        tneed |= 1u << w->target_unlock;
    if(w->target_kind == T_ENC)
        tneed |= 1u << U_GCC;
    kits(k, tneed);
    const ClNode* t = &w->node[w->target];
    go(k, t->box, w->target_kind == T_GIT ? t->parent : t->parent);
    look(k);
    switch(w->target_kind)
    {
        case T_PLAIN:
        case T_HIDE:
            walk_do(k, "cat", t->name, NULL, NULL);
            break;
        case T_ROOT:
            walk_do(k, "sudo", "-l", NULL, NULL);
            walk_do(k, "sudo", "cat", t->name, NULL);
            break;
        case T_IMG:
            walk_do(k, "exiftool", t->name, NULL, NULL);
            break;
        case T_BIN:
            walk_do(k, "strings", t->name, NULL, NULL);
            break;
        case T_ZIP:
        {
            const ClNode* z = &w->node[t->arg];
            walk_do(k, "unzip", z->name, NULL, NULL);
            walk_do(k, "cat", t->name, NULL, NULL);
            break;
        }
        case T_B64:
            walk_do(k, "base64 -d", t->name, NULL, NULL);
            break;
        case T_GIT:
            walk_do(k, "cd", t->name, NULL, NULL);
            walk_do(k, "git", "log", NULL, NULL);
            walk_do(k, "git", "show", NULL, NULL);
            break;
        case T_ENC:
        {
            // wget the decoder into the target's folder, build it, run it.
            for(unsigned r = 0; r < w->nres; r++)
                if(w->res[r].kind == R_FILE)
                    walk_do(k, "wget", w->res[r].label, NULL, NULL);
            look(k);
            walk_do(k, "gcc", "decoder.c", NULL, NULL);
            look(k);
            walk_do(k, "./", "decoder", t->name, NULL);
            break;
        }
    }
    return k->p.won && !k->failed;
}
