// SPDX-License-Identifier: MIT
// Case generator: builds a chain of fictional boxes, folders and clues.
#include "cl.h"
#include <string.h>

// ------------------------------------------------------------------ helpers
void cl_copy(char* dst, unsigned size, const char* src)
{
    unsigned i = 0;
    if(!size)
        return;
    for(; src && src[i] && i + 1 < size; i++)
        dst[i] = src[i];
    dst[i] = 0;
}

void cl_cat(char* dst, unsigned size, const char* src)
{
    unsigned n = (unsigned)strlen(dst);
    if(n < size)
        cl_copy(dst + n, size - n, src);
}

void cl_num(char* dst, unsigned size, unsigned value, unsigned width)
{
    char tmp[12];
    unsigned n = 0;
    do
    {
        tmp[n++] = (char)('0' + value % 10);
        value /= 10;
    } while(value && n < sizeof tmp);
    while(n < width && n < sizeof tmp)
        tmp[n++] = '0';
    unsigned i = 0;
    for(; i < n && i + 1 < size; i++)
        dst[i] = tmp[n - 1 - i];
    if(size)
        dst[i < size ? i : size - 1] = 0;
}

uint32_t cl_rand(uint32_t* s)
{
    uint32_t x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}

static unsigned pick(uint32_t* r, unsigned n)
{
    return n ? cl_rand(r) % n : 0;
}

void cl_b64(const char* in, char* out, unsigned size)
{
    static const char t[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    unsigned n = (unsigned)strlen(in), o = 0;
    for(unsigned i = 0; i < n && o + 5 < size; i += 3)
    {
        uint32_t v = (uint32_t)(uint8_t)in[i] << 16;
        if(i + 1 < n)
            v |= (uint32_t)(uint8_t)in[i + 1] << 8;
        if(i + 2 < n)
            v |= (uint8_t)in[i + 2];
        out[o++] = t[(v >> 18) & 63];
        out[o++] = t[(v >> 12) & 63];
        out[o++] = i + 1 < n ? t[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < n ? t[v & 63] : '=';
    }
    if(size)
        out[o < size ? o : size - 1] = 0;
}

unsigned cl_wrap(const char* text,
                 const char* first,
                 const char* rest,
                 ClLine* out,
                 unsigned max)
{
    unsigned count = 0;
    const char* s  = text;
    while(*s && count < max)
    {
        const char* lead = count ? rest : first;
        unsigned room    = CL_COLS - (unsigned)strlen(lead);
        unsigned len     = (unsigned)strlen(s);
        unsigned take    = len;
        if(len > room)
        {
            take = room;
            while(take > 0 && s[take] != ' ')
                take--;
            if(!take)
                take = room;
        }
        cl_copy(out[count], sizeof out[0], lead);
        unsigned at = (unsigned)strlen(out[count]);
        for(unsigned i = 0; i < take && at + 1 < sizeof out[0]; i++)
            out[count][at++] = s[i];
        out[count][at] = 0;
        count++;
        s += take;
        while(*s == ' ')
            s++;
    }
    return count;
}

void cl_path(const ClWorld* w, unsigned node, char* buf, unsigned size)
{
    unsigned chain[12], n = 0;
    while(node != NONE && w->node[node].parent != NONE && n < 12)
    {
        chain[n++] = node;
        node       = w->node[node].parent;
    }
    if(!n)
    {
        cl_copy(buf, size, "/");
        return;
    }
    buf[0] = 0;
    while(n--)
    {
        cl_cat(buf, size, "/");
        cl_cat(buf, size, w->node[chain[n]].name);
    }
}

static unsigned depth(const ClWorld* w, unsigned node)
{
    unsigned d = 0;
    while(w->node[node].parent != NONE)
    {
        node = w->node[node].parent;
        d++;
    }
    return d;
}

// ------------------------------------------------------------------ pools
static const char* const hosts[] = {"relay", "vault", "mail",  "build",
                                    "files", "cams",  "dock",  "ledger",
                                    "gate",  "print", "backup", "tills"};
static const char* const users[] = {"ops", "dev", "svc", "admin",
                                    "mo",  "kit", "jun", "ash"};
static const char* const folders[] = {
    "backup", "logs",  "old",   "ops",     "share", "notes",
    "data",   "misc",  "work",  "drop",    "cache", "stage",
    "archive", "spool", "keep",  "inbox",  "quiet", "night"};
static const char* const tops[] = {"srv", "var", "opt"};

typedef struct
{
    const char *org, *target, *detail[3];
} Theme;
static const Theme themes[] = {
    {"Veyrax Group", "roadmap", {"Project Lantern", "Ship date: Q3", "Budget: 4.2M"}},
    {"Ironveil Networks", "netmap", {"Core: rack 7", "VPN hub: Tarrow", "Uplink: 40G"}},
    {"Corvane Dynamics", "schematic", {"Drone arm, rev 6", "Motor: CD-40", "Test site: Moor 2"}},
    {"Nullspire Labs", "prototype", {"Chip: NS-9", "Yield: 61%", "Fab: line 3"}},
    {"Tarnis Grid", "gridplan", {"Substation 14", "Cutover: 02:00", "Backup: line C"}},
    {"Grayvault Holdings", "merger", {"Target: Vell & Co", "Offer: 1.1B", "Vote: Friday"}},
    {"Ostrel Systems", "watchlist", {"Cams online: 412", "Zone: Old Quarter", "Keep: 90 days"}},
    {"Zenthar Robotics", "firmware", {"Unit: ZR-7 arm", "Build 4.11", "Patch: Tuesday"}},
    {"Quorvix Data", "dossier", {"Client: Pale Fox", "Contract 7781", "Status: renewed"}},
    {"Mordaine Industries", "payroll", {"Staff: 2,140", "Run date: 28th", "Bonus pool: 6%"}},
    {"Saltrine Cloud", "billing", {"Tenant 3381", "Plan: Titan tier", "Owed: 18,400"}},
    {"Helvane Media", "campaign", {"Launch: May 3", "Spend: 900K", "Code: Red Kite"}},
    {"Drakmoor Logistics", "manifest", {"Dock 3, crate 12", "Spare rotor parts", "Ship: Grey Petrel"}},
    {"Solvane Biotech", "formula", {"Batch 7, vat 2", "Strain: SB-12", "Store at -80 C"}},
    {"Axiomar Corp", "blueprint", {"Tower 2, floor 40", "Server hall B", "Opens: autumn"}},
    {"Kelvrin Security", "audit", {"Finding 12: open", "Risk: high", "Owner: IT ops"}},
};
enum
{
    THEMES = sizeof themes / sizeof themes[0]
};

const char* cl_theme_org(const ClWorld* w)
{
    return themes[w->theme % THEMES].org;
}

const char* cl_theme_target(const ClWorld* w)
{
    return themes[w->theme % THEMES].target;
}

static const char* const fillers[][3] = {
    {"todo.txt", "Fix the printer.", "Order more tea."},
    {"readme.txt", "Nothing to see", "here, honestly."},
    {"lunch.txt", "Fri: pizza", "Mon: soup"},
    {"old.txt", "Archived.", "Ignore this."},
    {"draft.txt", "Dear team,", "(unfinished)"},
    {"rota.txt", "Mon: Pat", "Tue: Sam"},
    {"wifi.txt", "Guest wifi is", "down again."},
    {"notes.txt", "Meeting moved", "to Thursday."},
};
static const char* const words[] = {"ROUTE", "DRIFT", "EMBER",
                                    "PIVOT", "QUILL", "NOVA"};
static const char* const vars[]  = {"$NEXT", "$STASH", "$DROP", "$SPOT"};
static const char* const webs[]  = {"http://intra/", "http://wiki/",
                                    "http://status/"};

// ------------------------------------------------------------------ build
typedef struct
{
    ClWorld* w;
    uint32_t r;
} Gen;

static unsigned add_node(Gen* g,
                         unsigned box,
                         unsigned parent,
                         unsigned kind,
                         const char* name)
{
    ClWorld* w = g->w;
    if(w->nnodes >= MAX_NODES)
        return NONE;
    unsigned i  = w->nnodes++;
    ClNode* n   = &w->node[i];
    memset(n, 0, sizeof *n);
    n->box    = (uint8_t)box;
    n->parent = (uint8_t)parent;
    n->kind   = (uint8_t)kind;
    n->pay    = NONE;
    n->arg    = NONE;
    n->lead   = NONE;
    n->day    = (uint8_t)(1 + pick(&g->r, 20));
    cl_copy(n->name, sizeof n->name, name);
    if(name[0] == '.')
        n->flags |= NF_HIDDEN;
    return i;
}

static bool child_named(const ClWorld* w, unsigned parent, const char* name)
{
    for(unsigned i = 0; i < w->nnodes; i++)
        if(w->node[i].parent == parent && !strcmp(w->node[i].name, name))
            return true;
    return false;
}

static void text(ClNode* n, const char* a, const char* b, const char* c)
{
    const char* l[3] = {a, b, c};
    n->n             = 0;
    for(unsigned i = 0; i < 3; i++)
        if(l[i])
            cl_copy(n->line[n->n++], sizeof n->line[0], l[i]);
}

static unsigned add_pay(Gen* g, unsigned step)
{
    ClWorld* w = g->w;
    if(w->npays >= MAX_PAYS)
        return NONE;
    unsigned i = w->npays++;
    memset(&w->pay[i], 0, sizeof w->pay[0]);
    w->pay[i].step = (uint8_t)step;
    w->pay[i].dir  = NONE;
    return i;
}

static void say(ClPay* p, const char* s)
{
    if(p->n < PAY_LINES)
        cl_copy(p->line[p->n++], sizeof p->line[0], s);
}

static void say2(ClPay* p, const char* a, const char* b)
{
    char buf[40];
    cl_copy(buf, sizeof buf, a);
    cl_cat(buf, sizeof buf, b);
    say(p, buf);
}

static void grant(ClPay* p, unsigned kind, unsigned arg)
{
    unsigned slot = p->grant[0][0] == G_NONE ? 0 : 1;
    p->grant[slot][0] = (uint8_t)kind;
    p->grant[slot][1] = (uint8_t)arg;
}

static unsigned add_res(Gen* g, unsigned kind, const char* label)
{
    ClWorld* w = g->w;
    if(w->nres >= MAX_RES)
        return NONE;
    unsigned i = w->nres++;
    memset(&w->res[i], 0, sizeof w->res[0]);
    w->res[i].kind = (uint8_t)kind;
    w->res[i].pay  = NONE;
    w->res[i].node = NONE;
    cl_copy(w->res[i].label, sizeof w->res[0].label, label);
    return i;
}

// A new folder somewhere on the box whose path fits on one line.
static unsigned new_dir(Gen* g, unsigned box, unsigned max_depth)
{
    ClWorld* w = g->w;
    for(unsigned tries = 0; tries < 60; tries++)
    {
        static unsigned cand[MAX_NODES];
        unsigned n = 0;
        for(unsigned i = 0; i < w->nnodes; i++)
        {
            const ClNode* d = &w->node[i];
            if(d->box == box && d->kind == N_DIR && d->parent != NONE &&
               !(d->flags & NF_REPO) && d->name[0] != '.' &&
               !(w->node[d->parent].flags & NF_REPO) &&
               depth(w, i) < max_depth && strcmp(d->name, "home"))
                cand[n++] = i;
        }
        if(!n)
            return NONE;
        unsigned parent = cand[pick(&g->r, n)];
        const char* name =
            folders[pick(&g->r, sizeof folders / sizeof folders[0])];
        if(child_named(w, parent, name))
            continue;
        char path[64];
        cl_path(w, parent, path, sizeof path);
        if(strlen(path) + 1 + strlen(name) > CL_COLS)
            continue;
        return add_node(g, box, parent, N_DIR, name);
    }
    return NONE;
}

static void make_box(Gen* g, unsigned b, const char* host, const char* user)
{
    ClWorld* w = g->w;
    ClBox* x   = &w->box[b];
    cl_copy(x->host, sizeof x->host, host);
    cl_copy(x->user, sizeof x->user, user);
    x->port = (uint16_t)(b ? 2200 + pick(&g->r, 90) : 22);
    char num[8];
    cl_num(num, sizeof num, x->port, 1);
    cl_copy(x->login, sizeof x->login, "-p ");
    cl_cat(x->login, sizeof x->login, num);
    cl_cat(x->login, sizeof x->login, " ");
    cl_cat(x->login, sizeof x->login, user);
    cl_cat(x->login, sizeof x->login, "@");
    cl_cat(x->login, sizeof x->login, host);
    x->root          = (uint8_t)add_node(g, b, NONE, N_DIR, "/");
    unsigned home    = add_node(g, b, x->root, N_DIR, "home");
    x->home          = (uint8_t)add_node(g, b, home, N_DIR, user);
    unsigned ntops   = 1 + pick(&g->r, 3);
    unsigned first   = pick(&g->r, 3);
    for(unsigned i = 0; i < ntops; i++)
        add_node(g, b, x->root, N_DIR, tops[(first + i) % 3]);
    x->known = b == 0;
}

static uint32_t needs(unsigned kind, bool enc_var)
{
    switch(kind)
    {
        case S_LOGIN:
            return 1u << U_SSH;
        case S_HIDDEN:
            return 1u << U_LSA;
        case S_LOG:
            return 1u << U_GREP;
        case S_BIN:
            return 1u << U_STRINGS;
        case S_IMG:
            return 1u << U_EXIF;
        case S_ZIP:
            return 1u << U_UNZIP;
        case S_VAR:
            return (1u << U_ECHO) |
                   (enc_var ? (1u << U_PIPE) | (1u << U_BASE64) : 0);
        case S_NEWEST:
            return 1u << U_LSLA;
        case S_HUGE:
            return (1u << U_PIPE) | (1u << U_STRINGS) | (1u << U_GREP);
        case S_B64:
            return 1u << U_BASE64;
        case S_GIT:
            return 1u << U_GIT;
        case S_CURL:
            return 1u << U_CURL;
        case S_NC:
            return 1u << U_NC;
        case S_SUDO:
            return 1u << U_SUDO;
        case S_WGET:
            return 1u << U_WGET;
        case S_SCAN:
            return 1u << U_NMAP;
        case S_EXPLOIT:
            return 1u << U_SPLOIT;
        case S_FTYPE:
            return 1u << U_FILE;
        case S_HEADER:
            return 1u << U_XXD;
        case S_CARVE:
            return 1u << U_BINWALK;
        case S_PCAP:
            return 1u << U_TSHARK;
        case S_FLS:
        case S_ICAT:
            return 1u << U_TSK;
        default:
            return 0;
    }
}

static bool is_action(unsigned kind)
{
    return kind == S_VAR || kind == S_CURL || kind == S_NC || kind == S_WGET ||
           kind == S_SCAN || kind == S_EXPLOIT;
}

// Steps that hand you the next box: a login file, or an exploit found
// with searchsploit.
static bool is_login(unsigned kind)
{
    return kind == S_LOGIN || kind == S_EXPLOIT;
}

// Fictional services and versions for nmap to find.
static const char* const services[] = {"vaultd 1.4",   "gatekeep 2.1", "lanternd 0.9",
                                       "mossweb 1.7",  "pagerd 2.0",   "ferryd 4.4",
                                       "tallyd 3.2",   "quayd 1.1"};

static const uint8_t target_unlocks[] = {NONE,     U_EXIF, U_STRINGS, U_UNZIP,
                                         U_BASE64, U_GIT,  U_GCC,     U_SUDO,
                                         U_LSA};

static void shuffle(Gen* g, uint8_t* a, unsigned n)
{
    for(unsigned i = n; i > 1; i--)
    {
        unsigned j = pick(&g->r, i);
        uint8_t t  = a[i - 1];
        a[i - 1]   = a[j];
        a[j]       = t;
    }
}

// Picks up to want gadgets from pool that don't need the target's tool.
static unsigned draw(Gen* g,
                     const uint8_t* pool,
                     unsigned n,
                     unsigned want,
                     uint8_t* out,
                     bool enc_var)
{
    uint8_t tmp[STEP_KINDS];
    memcpy(tmp, pool, n);
    shuffle(g, tmp, n);
    unsigned got = 0;
    uint32_t ban = g->w->target_unlock == NONE
                       ? 0
                       : 1u << g->w->target_unlock;
    for(unsigned i = 0; i < n && got < want; i++)
    {
        unsigned k = tmp[i];
        if(needs(k, enc_var) & ban)
            continue;
        if(k == S_GIT && g->w->target_kind == T_GIT)
            continue;
        out[got++] = (uint8_t)k;
    }
    return got;
}

// Puts the logins between the gadgets. The case's shape decides where the
// hops fall, so the route isn't laid out the same way every time.
static void place(Gen* g,
                  const uint8_t* mix,
                  unsigned m,
                  unsigned logins,
                  uint8_t* kinds,
                  unsigned* n)
{
    bool cut[12] = {false};
    if(logins > m)
        logins = m;
    for(unsigned k = 0; k < logins; k++)
    {
        unsigned at;
        if(g->w->shape == SH_EARLY)
            at = k; // hop out fast, then dig on the far box
        else if(g->w->shape == SH_LATE)
            at = m - 1 - k; // dig at home, then hop
        else
            do
                at = pick(&g->r, m);
            while(cut[at]);
        cut[at] = true;
    }
    for(unsigned i = 0; i < m; i++)
    {
        if(cut[i])
            kinds[(*n)++] = S_LOGIN;
        kinds[(*n)++] = mix[i];
    }
}

static void plan(Gen* g, uint8_t* kinds, unsigned* count, bool* enc_var)
{
    ClWorld* w = g->w;
    unsigned n = 0;
    static const uint8_t beg[] = {S_HIDDEN, S_LOG, S_BIN, S_IMG, S_ZIP, S_VAR};
    static const uint8_t mid[] = {S_NEWEST, S_HUGE, S_B64, S_GIT,
                                  S_CURL,   S_NC,   S_VAR};
    uint8_t a[8], b[8];
    *enc_var = w->level >= LV_INTER && w->target_kind != T_B64;
    kinds[n++] = S_NOTE;
    switch(w->level)
    {
        case LV_NOOB:
            kinds[n++] = S_NOTE;
            if(pick(&g->r, 2))
                kinds[n++] = S_NOTE;
            kinds[n++] = S_LOGIN;
            kinds[n++] = S_NOTE;
            break;
        case LV_BEGIN:
        {
            // 2 to 4 tools and 1 or 2 hops (2 or 3 boxes).
            unsigned got = draw(g, beg, sizeof beg, 2 + pick(&g->r, 3), a, false);
            unsigned logins = got >= 3 && pick(&g->r, 2) ? 2 : 1;
            place(g, a, got, logins, kinds, &n);
            break;
        }
        case LV_INTER:
        case LV_ADV:
        case LV_FSOC:
        {
            unsigned got_mid = draw(g, mid, sizeof mid, w->level == LV_INTER ? 2 + pick(&g->r, 2) : 3,
                                    a, *enc_var);
            unsigned got_beg = draw(g, beg, sizeof beg, 1 + pick(&g->r, 2), b, *enc_var);
            uint8_t mix[12];
            unsigned m = 0;
            for(unsigned i = 0; i < got_mid; i++)
                mix[m++] = a[i];
            for(unsigned i = 0; i < got_beg; i++)
                mix[m++] = b[i];
            // Advanced adds root or a download now and then, but not every
            // case ends the same way.
            if(w->level >= LV_ADV)
            {
                if(w->target_kind != T_ROOT && pick(&g->r, 5) < 3)
                    mix[m++] = S_SUDO;
                else if(w->target_kind == T_ROOT && pick(&g->r, 2))
                    mix[m++] = S_WGET;
            }
            shuffle(g, mix, m);
            unsigned logins = w->level >= LV_ADV ? 2 + pick(&g->r, 2) : 2;
            place(g, mix, m, logins, kinds, &n);
            break;
        }
    }
    // After every login, the next step must be a file on the new box.
    for(unsigned i = 0; i + 1 < n; i++)
        if(kinds[i] == S_LOGIN && is_action(kinds[i + 1]))
        {
            for(unsigned j = i + 2; j < n; j++)
                if(!is_action(kinds[j]) && kinds[j] != S_LOGIN)
                {
                    uint8_t t    = kinds[i + 1];
                    kinds[i + 1] = kinds[j];
                    kinds[j]     = t;
                    break;
                }
            if(is_action(kinds[i + 1]))
            {
                memmove(&kinds[i + 2], &kinds[i + 1], n - i - 1);
                kinds[i + 1] = S_NOTE;
                n++;
            }
        }
    if(kinds[n - 1] == S_LOGIN)
        kinds[n++] = S_NOTE;
    // F Society: every way into a new box is found by scanning it and
    // looking up what runs there.
    // Most hops, and always at least one, need a scan; the rest are
    // plain logins lying around.
    if(w->level == LV_FSOC)
    {
        unsigned hops = 0;
        for(unsigned i = 0; i < n; i++)
            hops += kinds[i] == S_LOGIN;
        unsigned must = pick(&g->r, hops ? hops : 1), hop = 0;
        for(unsigned i = 0; i < n && n < MAX_STEPS + 3; i++)
            if(kinds[i] == S_LOGIN)
            {
                bool scan = hop == must || pick(&g->r, 3) != 0;
                hop++;
                if(!scan)
                    continue;
                memmove(&kinds[i + 1], &kinds[i], n - i);
                kinds[i]     = S_SCAN;
                kinds[i + 1] = S_EXPLOIT;
                n++;
                i++;
            }
    }
    // Keep within limits: drop middle gadgets that don't follow a login.
    unsigned room = MAX_STEPS - (w->target_kind == T_ENC && !w->local_decoder ? 1u : 0u);
    while(n > room)
    {
        unsigned drop = 0;
        for(unsigned i = n - 1; i > 1; i--)
            if(!is_login(kinds[i]) && kinds[i] != S_SCAN && !is_login(kinds[i - 1]))
            {
                drop = i;
                break;
            }
        if(!drop)
            drop = n - 1;
        memmove(&kinds[drop], &kinds[drop + 1], n - drop - 1);
        n--;
    }
    if(w->target_kind == T_ENC && !w->local_decoder)
        kinds[n++] = S_WGET; // fetches the decoder source
    *count = n;
}

static void name_with(char* buf, unsigned size, const char* base, const char* ext)
{
    cl_copy(buf, size, base);
    cl_cat(buf, size, ext);
}

// Text that leads from one step to the next one.
static void point(Gen* g, ClPay* p, unsigned next)
{
    ClWorld* w = g->w;
    char path[40];
    if(next >= w->nsteps)
    {
        const ClNode* t = &w->node[w->target];
        cl_path(w, t->parent, path, sizeof path);
        p->dir = t->parent;
        p->box = t->box;
        cl_copy(p->path, sizeof p->path, path);
        say2(p, "The ", themes[w->theme].target);
        say2(p, "is on ", w->box[t->box].host);
        say(p, path);
        if(w->target_unlock != NONE)
            say2(p, "You'll need ", cl_unlock_name(w->target_unlock));
        return;
    }
    const ClStep* s = &w->step[next];
    if(s->dir != NONE)
    {
        cl_path(w, s->dir, path, sizeof path);
        p->dir = s->dir;
        p->box = s->box;
        cl_copy(p->path, sizeof p->path, path);
    }
    static const char* const lead[] = {"Next stop:", "Moved it to",
                                       "Look in"};
    switch(s->kind)
    {
        case S_NOTE:
        case S_LOGIN:
            say(p, lead[pick(&g->r, 3)]);
            say(p, path);
            break;
        case S_HIDDEN:
            say(p, "Look in");
            say(p, path);
            say(p, "It's a hidden file.");
            break;
        case S_LOG:
            say(p, "Check the log in");
            say(p, path);
            say2(p, "Lines tagged ", w->res[s->res].label);
            grant(p, G_RES, s->res);
            break;
        case S_BIN:
            say(p, "A dump sits in");
            say(p, path);
            break;
        case S_IMG:
            say(p, "A photo in");
            say(p, path);
            say(p, "has a note on it.");
            break;
        case S_ZIP:
            say(p, "Zipped it up in");
            say(p, path);
            break;
        case S_NEWEST:
            say(p, "Reports are in");
            say(p, path);
            say(p, "Newest one counts.");
            break;
        case S_HUGE:
            say(p, "Firmware dump in");
            say(p, path);
            say2(p, "Grep it for ", w->res[s->res].label);
            grant(p, G_RES, s->res);
            break;
        case S_B64:
            say(p, "Encoded note in");
            say(p, path);
            break;
        case S_GIT:
            say(p, "A repo in");
            say(p, path);
            say(p, "Check its branches.");
            break;
        case S_SUDO:
            say(p, "Root keeps it in");
            say(p, path);
            say(p, "Maybe sudo helps.");
            break;
        case S_VAR:
            say(p, "Next path is in");
            say(p, w->res[s->res].label);
            grant(p, G_RES, s->res);
            break;
        case S_CURL:
            say(p, "Intranet server:");
            say(p, w->res[s->res].label);
            say(p, "Read its headers.");
            grant(p, G_RES, s->res);
            break;
        case S_NC:
            say(p, "A service runs at");
            say(p, w->res[s->res].label);
            grant(p, G_RES, s->res);
            break;
        case S_WGET:
            say(p, "Grab this file:");
            say(p, w->res[s->res].label);
            grant(p, G_RES, s->res);
            break;
        case S_SCAN:
            say2(p, "New box: ", w->res[s->res].label);
            say(p, "Scan it for a way in.");
            grant(p, G_RES, s->res);
            break;
        case S_EXPLOIT:
            say(p, "Look that up:");
            say(p, w->res[s->res].label);
            grant(p, G_RES, s->res);
            break;
    }
}

static void intel(Gen* g, ClPay* p)
{
    ClWorld* w     = g->w;
    const Theme* t = &themes[w->theme];
    char head[24], num[8];
    unsigned i = 0;
    for(; t->target[i] && i < 12; i++)
        head[i] = (char)(t->target[i] - 32);
    head[i] = 0;
    cl_num(num, sizeof num, 1000 + pick(&g->r, 9000), 4);
    cl_cat(head, sizeof head, " #");
    cl_cat(head, sizeof head, num);
    say(p, head);
    for(unsigned j = 0; j < 3; j++)
        say(p, t->detail[j]);
    p->final = true;
}

static unsigned filler(Gen* g, unsigned box, unsigned dir)
{
    unsigned k = pick(&g->r, sizeof fillers / sizeof fillers[0]);
    if(child_named(g->w, dir, fillers[k][0]))
        return NONE;
    unsigned f = add_node(g, box, dir, N_TEXT, fillers[k][0]);
    if(f != NONE)
        text(&g->w->node[f], fillers[k][1], fillers[k][2], NULL);
    return f;
}

// Kits: one for each tool a step needs that you don't start with.
static void place_kits(Gen* g, unsigned n, bool enc_var)
{
    ClWorld* w = g->w;
    uint32_t have = w->start_unlocks;
    for(unsigned i = 0; i <= n; i++)
    {
        uint32_t need = i < n ? needs(w->step[i].kind, enc_var) : 0;
        if(i == n && w->target_unlock != NONE)
            need = 1u << w->target_unlock;
        if(i == n && w->target_kind == T_ENC)
            need |= 1u << U_GCC;
        need &= ~have;
        if(!need)
            continue;
        // A step's kits wait at the place before it. The target's tool
        // waits at the last step, so the target is found first.
        unsigned at = i == 0 ? 0 : i - 1;
        if(i == n)
            at = n - 1;
        while(at > 0 && w->step[at].dir == NONE)
            at--;
        unsigned kbox = w->step[at].box, kdir = w->step[at].dir;
        for(unsigned u = 0; u < UNLOCKS; u++)
        {
            if(!(need & (1u << u)))
                continue;
            char nm[16];
            unsigned at_c = 0;
            // "ls -a" becomes "ls-a.kit": file names have no spaces.
            const char* kn = u == U_SPLOIT ? "sploit" : u == U_TSK ? "sleuthkit" : cl_unlock_name(u);
            for(const char* c = kn; *c && at_c < 9; c++)
                if(*c != ' ' && *c != '|')
                    nm[at_c++] = *c;
            nm[at_c] = 0;
            cl_cat(nm, sizeof nm, ".kit");
            unsigned k = add_node(g, kbox, kdir, N_KIT, nm);
            if(k != NONE)
            {
                w->node[k].arg = (uint8_t)u;
                w->kit_of[u]   = (uint8_t)k;
            }
            have |= 1u << u;
        }
    }

}

void cl_generate(ClWorld* w, unsigned level, uint32_t seed)
{
    memset(w, 0, sizeof *w);
    Gen gen = {w, seed ? seed : 1};
    Gen* g  = &gen;
    for(unsigned i = 0; i < 4; i++)
        cl_rand(&g->r);
    w->seed   = seed;
    w->level  = (uint8_t)(level < LEVELS ? level : LV_NOOB);
    w->theme  = (uint8_t)pick(&g->r, THEMES);
    w->target = NONE;
    memset(w->kit_of, NONE, sizeof w->kit_of);
    static const uint32_t starts[] = {
        (1u << U_LS) | (1u << U_CD) | (1u << U_CAT) | (1u << U_PWD),
        (1u << U_LS) | (1u << U_CD) | (1u << U_CAT) | (1u << U_PWD) |
            (1u << U_SSH),
        0x7FFu, // everything up to echo
        0xFFFFu, // everything up to nc
        (1u << U_NMAP) - 1u // everything up to wget
    };
    w->start_unlocks = starts[w->level];
    static const uint8_t targets[LEVELS][2] = {
        {T_PLAIN, T_PLAIN}, {T_IMG, T_BIN}, {T_B64, T_GIT}, {T_ENC, T_ROOT},
        {T_ENC, T_ROOT}};
    w->target_kind = targets[w->level][pick(&g->r, 2)];
    if(w->level == LV_BEGIN)
    {
        static const uint8_t beg_targets[] = {T_IMG, T_BIN, T_ZIP, T_HIDE};
        w->target_kind = beg_targets[pick(&g->r, 4)];
    }
    w->target_unlock = target_unlocks[w->target_kind];
    w->shape         = (uint8_t)(w->level == LV_NOOB ? SH_SPREAD : pick(&g->r, SHAPES));
    w->local_decoder = w->target_kind == T_ENC && pick(&g->r, 2);

    // Boxes: your foothold, then one per login.
    uint8_t kinds[MAX_STEPS + 8];
    unsigned n;
    bool enc_var;
    plan(g, kinds, &n, &enc_var);
    if(n > MAX_STEPS)
        n = MAX_STEPS;
    unsigned logins = 0;
    for(unsigned i = 0; i < n; i++)
        logins += is_login(kinds[i]);
    w->nboxes = (uint8_t)(1 + logins);
    if(w->nboxes > MAX_BOXES)
        w->nboxes = MAX_BOXES;
    uint8_t hostpick[12];
    for(unsigned i = 0; i < 12; i++)
        hostpick[i] = (uint8_t)i;
    shuffle(g, hostpick, 12);
    make_box(g, 0, "kiosk", "guest");
    for(unsigned b = 1; b < w->nboxes; b++)
        make_box(g, b, hosts[hostpick[b]], users[pick(&g->r, 8)]);

    unsigned max_depth = w->level >= LV_INTER ? 4 : 3;
    w->nsteps          = (uint8_t)n;
    unsigned box = 0, dir = w->box[0].home;
    uint8_t wordpick[6];
    for(unsigned i = 0; i < 6; i++)
        wordpick[i] = (uint8_t)i;
    shuffle(g, wordpick, 6);
    unsigned nwords = 0, nvars = 0, nwebs = 0;
    unsigned nsvcs = pick(&g->r, sizeof services / sizeof services[0]); // no repeats
    // Decoy words are always offered to grep.
    unsigned decoy = add_res(g, R_WORD, "error");
    w->res[decoy].known = true;
    decoy               = add_res(g, R_WORD, "admin");
    w->res[decoy].known = true;

    // Pass 1: places, nodes and resources for each step.
    for(unsigned i = 0; i < n; i++)
    {
        ClStep* s  = &w->step[i];
        s->kind    = kinds[i];
        s->node    = NONE;
        s->res     = NONE;
        s->unlock  = NONE;
        s->pay     = (uint8_t)add_pay(g, i);
        if(i > 0 && is_login(kinds[i - 1]) && box + 1 < w->nboxes)
            box++;
        if(i == 0)
            dir = w->box[0].home;
        else if(!is_action(s->kind))
        {
            unsigned d = new_dir(g, box, max_depth);
            if(d != NONE)
                dir = d;
        }
        s->box = (uint8_t)box;
        s->dir = is_action(s->kind) ? NONE : (uint8_t)dir;
        char nm[16];
        switch(s->kind)
        {
            case S_NOTE:
            {
                static const char* const names[] = {"memo.txt", "note.txt",
                                                    "handover.txt"};
                s->node = (uint8_t)add_node(g, box, dir, N_TEXT,
                                            i ? names[pick(&g->r, 3)]
                                              : "start.txt");
                break;
            }
            case S_LOGIN:
                s->node = (uint8_t)add_node(g, box, dir, N_TEXT, "login.txt");
                break;
            case S_HIDDEN:
            {
                static const char* const names[] = {".plan", ".stash",
                                                    ".old_note"};
                s->node =
                    (uint8_t)add_node(g, box, dir, N_TEXT, names[pick(&g->r, 3)]);
                break;
            }
            case S_LOG:
                s->res  = (uint8_t)add_res(g, R_WORD, words[wordpick[nwords++ % 6]]);
                s->node = (uint8_t)add_node(g, box, dir, N_LOG,
                                            pick(&g->r, 2) ? "access.log"
                                                           : "sys.log");
                w->node[s->node].arg = s->res;
                break;
            case S_BIN:
                s->node = (uint8_t)add_node(g, box, dir, N_BIN,
                                            pick(&g->r, 2) ? "dump.bin"
                                                           : "core.bin");
                break;
            case S_IMG:
                s->node = (uint8_t)add_node(g, box, dir, N_IMG,
                                            pick(&g->r, 2) ? "cam_07.jpg"
                                                           : "badge.jpg");
                break;
            case S_ZIP:
            {
                unsigned z = add_node(g, box, dir, N_ZIP, "old.zip");
                s->node    = (uint8_t)add_node(g, box, dir, N_TEXT, "packed.txt");
                w->node[s->node].flags |= NF_PACKED;
                w->node[s->node].arg = (uint8_t)z;
                break;
            }
            case S_VAR:
                s->res = (uint8_t)add_res(g, R_VAR, vars[nvars++ % 4]);
                w->res[s->res].pay = s->pay;
                w->res[s->res].enc = enc_var;
                break;
            case S_NEWEST:
            {
                unsigned newest = pick(&g->r, 4);
                for(unsigned k = 0; k < 4; k++)
                {
                    char num[4];
                    cl_num(num, sizeof num, k + 1, 2);
                    name_with(nm, sizeof nm, "report_", num);
                    cl_cat(nm, sizeof nm, ".txt");
                    unsigned r = add_node(g, box, dir, N_TEXT, nm);
                    w->node[r].day = (uint8_t)(3 + k * 2);
                    text(&w->node[r], "Old figures.", "Nothing new.", NULL);
                    if(k == newest)
                    {
                        w->node[r].day = 27;
                        s->node        = (uint8_t)r;
                    }
                }
                break;
            }
            case S_HUGE:
                s->res  = (uint8_t)add_res(g, R_WORD, words[wordpick[nwords++ % 6]]);
                s->node = (uint8_t)add_node(g, box, dir, N_BIN, "fw.bin");
                w->node[s->node].flags |= NF_HUGE;
                w->node[s->node].arg = s->res;
                break;
            case S_B64:
                s->node = (uint8_t)add_node(g, box, dir, N_B64, "msg.b64");
                break;
            case S_GIT:
            {
                unsigned repo = add_node(g, box, dir, N_DIR, "wiki");
                w->node[repo].flags |= NF_REPO;
                unsigned rd = add_node(g, box, repo, N_TEXT, "README");
                text(&w->node[rd], "Team wiki.", "Be nice.", NULL);
                unsigned gd = add_node(g, box, repo, N_DIR, ".git");
                (void)gd;
                s->node = (uint8_t)add_node(g, box, repo, N_TEXT, "notes.txt");
                w->node[s->node].flags |= NF_DEV;
                w->repo.active = true;
                w->repo.dev    = true;
                w->repo.dir    = (uint8_t)repo;
                w->repo.pay    = NONE;
                cl_copy(w->repo.log[0], sizeof w->repo.log[0], "c41a fix typo");
                cl_copy(w->repo.log[1], sizeof w->repo.log[0], "77b0 first commit");
                break;
            }
            case S_CURL:
                s->res = (uint8_t)add_res(g, R_URL, webs[nwebs++ % 3]);
                w->res[s->res].pay = s->pay;
                break;
            case S_NC:
            {
                char label[22];
                cl_copy(label, sizeof label, hosts[hostpick[11 - (i % 3)]]);
                cl_cat(label, sizeof label, " 9001");
                s->res = (uint8_t)add_res(g, R_SVC, label);
                w->res[s->res].pay = s->pay;
                break;
            }
            case S_SCAN:
            {
                unsigned nb = box + 1 < w->nboxes ? box + 1u : box;
                s->res      = (uint8_t)add_res(g, R_HOST, w->box[nb].host);
                w->res[s->res].pay = s->pay;
                break;
            }
            case S_EXPLOIT:
                s->res = (uint8_t)add_res(
                    g, R_VULN, services[nsvcs++ % (sizeof services / sizeof services[0])]);
                w->res[s->res].pay = s->pay;
                break;
            case S_SUDO:
                s->node = (uint8_t)add_node(g, box, dir, N_TEXT, "keys.txt");
                w->node[s->node].flags |= NF_ROOT;
                break;
            case S_WGET:
            {
                bool decoder = w->target_kind == T_ENC && i == n - 1;
                s->res = (uint8_t)add_res(g, R_FILE,
                                          decoder ? "http://dl/decoder.c"
                                                  : "http://dl/brief.txt");
                s->node = (uint8_t)add_node(g, box, NONE,
                                            decoder ? N_SRC : N_TEXT,
                                            decoder ? "decoder.c" : "brief.txt");
                w->node[s->node].flags |= NF_REMOTE;
                w->res[s->res].node = s->node;
                if(decoder)
                {
                    unsigned exe = add_node(g, box, NONE, N_EXE, "decoder");
                    w->node[exe].flags |= NF_REMOTE;
                    w->node[s->node].arg = (uint8_t)exe;
                }
                break;
            }
        }
        if(s->node != NONE)
            w->node[s->node].pay = s->pay;
        uint32_t need = needs(s->kind, enc_var) & ~w->start_unlocks;
        for(unsigned u = 0; u < UNLOCKS; u++)
            if(need & (1u << u))
                s->unlock = (uint8_t)u;
    }

    // The target. On Noob it waits at the end; later levels let you find
    // it early, before you have the tool to read it.
    {
        unsigned tbox, tdir;
        if(w->level == LV_NOOB)
        {
            tbox    = w->step[n - 1].box;
            unsigned d = new_dir(g, tbox, max_depth);
            tdir = d != NONE ? d : w->box[tbox].home;
        }
        else
        {
            unsigned cand[MAX_STEPS], m = 0;
            // A return trip: the target sits back on the first box, and
            // its tool is out on the far one.
            if(w->shape == SH_BACK && w->nboxes > 1)
                for(unsigned i = 0; i + 1 < n; i++)
                    if(w->step[i].dir != NONE && w->step[i].box == 0 &&
                       w->step[i].kind != S_LOGIN)
                        cand[m++] = i;
            if(!m)
                for(unsigned i = 1; i + 1 < n; i++)
                    if(w->step[i].dir != NONE && w->step[i].kind != S_LOGIN)
                        cand[m++] = i;
            if(!m)
                cand[m++] = 0;
            unsigned k = cand[pick(&g->r, m)];
            tbox       = w->step[k].box;
            tdir       = w->step[k].dir;
        }
        w->target_box = (uint8_t)tbox;
        unsigned tp   = add_pay(g, n);
        intel(g, &w->pay[tp]);
        const char* base = themes[w->theme].target;
        char nm[16];
        switch(w->target_kind)
        {
            case T_PLAIN:
            case T_ROOT:
                name_with(nm, sizeof nm, base, ".txt");
                w->target = (uint8_t)add_node(g, tbox, tdir, N_TEXT, nm);
                if(w->target_kind == T_ROOT)
                    w->node[w->target].flags |= NF_ROOT;
                break;
            case T_IMG:
                name_with(nm, sizeof nm, base, ".jpg");
                w->target = (uint8_t)add_node(g, tbox, tdir, N_IMG, nm);
                break;
            case T_BIN:
                name_with(nm, sizeof nm, base, ".bin");
                w->target = (uint8_t)add_node(g, tbox, tdir, N_BIN, nm);
                break;
            case T_ZIP:
            {
                name_with(nm, sizeof nm, base, ".zip");
                unsigned z = add_node(g, tbox, tdir, N_ZIP, nm);
                name_with(nm, sizeof nm, base, ".txt");
                w->target = (uint8_t)add_node(g, tbox, tdir, N_TEXT, nm);
                w->node[w->target].flags |= NF_PACKED;
                w->node[w->target].arg = (uint8_t)z;
                break;
            }
            case T_B64:
                name_with(nm, sizeof nm, base, ".b64");
                w->target = (uint8_t)add_node(g, tbox, tdir, N_B64, nm);
                break;
            case T_ENC:
                name_with(nm, sizeof nm, base, ".enc");
                w->target = (uint8_t)add_node(g, tbox, tdir, N_ENC, nm);
                if(w->local_decoder)
                {
                    // Someone left the decoder's source right beside it.
                    unsigned src = add_node(g, tbox, tdir, N_SRC, "decoder.c");
                    unsigned exe = add_node(g, tbox, NONE, N_EXE, "decoder");
                    if(src != NONE && exe != NONE)
                    {
                        text(&w->node[src], "// decoder.c: run", "// ./decoder FILE", NULL);
                        w->node[exe].flags |= NF_REMOTE;
                        w->node[src].arg = (uint8_t)exe;
                    }
                }
                break;
            case T_HIDE:
                name_with(nm, sizeof nm, ".", base);
                w->target = (uint8_t)add_node(g, tbox, tdir, N_TEXT, nm);
                break;
            case T_GIT:
            {
                unsigned repo = add_node(g, tbox, tdir, N_DIR, "site");
                w->node[repo].flags |= NF_REPO;
                unsigned ix = add_node(g, tbox, repo, N_TEXT, "index.html");
                text(&w->node[ix], "<h1>welcome</h1>", NULL, NULL);
                add_node(g, tbox, repo, N_DIR, ".git");
                w->repo.active = true;
                w->repo.dev    = false;
                w->repo.dir    = (uint8_t)repo;
                w->repo.pay    = (uint8_t)tp;
                char line[24];
                name_with(line, sizeof line, "a1f3 remove ", base);
                cl_copy(w->repo.log[0], sizeof w->repo.log[0], line);
                name_with(line, sizeof line, "9c2e add ", base);
                cl_copy(w->repo.log[1], sizeof w->repo.log[0], line);
                cl_copy(w->repo.log[2], sizeof w->repo.log[0], "77b0 first commit");
                w->target = (uint8_t)repo;
                break;
            }
        }
        if(w->target_kind != T_GIT)
            w->node[w->target].pay = (uint8_t)tp;
    }

    // Pass 2: the words of every payload.
    for(unsigned i = 0; i < n; i++)
    {
        ClStep* s = &w->step[i];
        ClPay* p  = &w->pay[s->pay];
        switch(s->kind)
        {
            case S_SCAN:
            {
                // What nmap prints: ssh on its port and one more service.
                unsigned nb = s->box + 1 < w->nboxes ? s->box + 1u : s->box;
                char line[24], num[8];
                cl_num(num, sizeof num, w->box[nb].port, 1);
                cl_copy(line, sizeof line, num);
                cl_cat(line, sizeof line, "/tcp");
                while(strlen(line) < 10)
                    cl_cat(line, sizeof line, " ");
                cl_cat(line, sizeof line, "ssh");
                say(p, line);
                static const char* const ports[] = {"8080/tcp  ", "8443/tcp  ",
                                                    "9090/tcp  ", "5000/tcp  "};
                cl_copy(line, sizeof line, ports[pick(&g->r, 4)]);
                if(i + 1 < n && w->step[i + 1].kind == S_EXPLOIT)
                    cl_cat(line, sizeof line, w->res[w->step[i + 1].res].label);
                say(p, line);
                break;
            }
            case S_LOGIN:
            case S_EXPLOIT:
            {
                unsigned nb = s->box + 1 < w->nboxes ? s->box + 1u : s->box;
                if(s->kind == S_EXPLOIT)
                    say(p, "Default login left:");
                char port[8];
                cl_num(port, sizeof port, w->box[nb].port, 1);
                say2(p, "ssh -p ", port);
                char who[20];
                cl_copy(who, sizeof who, w->box[nb].user);
                cl_cat(who, sizeof who, "@");
                cl_cat(who, sizeof who, w->box[nb].host);
                say(p, who);
                grant(p, G_LOGIN, nb);
                break;
            }
            case S_LOG:
                say2(p, "[", w->res[s->res].label);
                cl_cat(p->line[p->n - 1], sizeof p->line[0], "] 03:12");
                break;
            case S_HUGE:
                say2(p, w->res[s->res].label, ": see below");
                break;
            case S_GIT:
                say(p, "Dev branch notes:");
                break;
            case S_SUDO:
                say(p, "Root only. Thanks.");
                break;
            default:
                break;
        }
        if(s->kind == S_WGET && w->node[s->node].kind == N_SRC)
        {
            say(p, "// decoder.c: run");
            say(p, "// ./decoder FILE");
            point(g, p, n);
            continue;
        }
        point(g, p, i + 1);
    }

    place_kits(g, n, enc_var);

    // Decoys: extra folders and harmless files.
    static const uint8_t decoys[LEVELS] = {1, 3, 4, 5, 5};
    uint8_t spare[MAX_BOXES][6];
    unsigned nspare[MAX_BOXES] = {0};
    for(unsigned b = 0; b < w->nboxes; b++)
        for(unsigned k = 0; k < decoys[w->level]; k++)
        {
            unsigned d = new_dir(g, b, max_depth);
            if(d == NONE)
                break;
            if(nspare[b] < 6)
                spare[b][nspare[b]++] = (uint8_t)d;
            filler(g, b, d);
            if(w->level >= LV_INTER && pick(&g->r, 2))
                filler(g, b, d);
        }
    for(unsigned i = 0; i < n; i++)
        if(w->step[i].dir != NONE && pick(&g->r, 2))
            filler(g, w->step[i].box, w->step[i].dir);
    if(w->level == LV_NOOB)
        return;

    // A second way into a box: a spare copy of one login, somewhere else.
    if(pick(&g->r, 10) < (w->level == LV_BEGIN ? 4u : 7u))
    {
        unsigned cand[MAX_STEPS], m = 0;
        for(unsigned i = 0; i < n; i++)
            if(w->step[i].kind == S_LOGIN && nspare[w->step[i].box])
                cand[m++] = i;
        if(m)
        {
            const ClStep* s = &w->step[cand[pick(&g->r, m)]];
            unsigned sb     = s->box;
            unsigned d      = spare[sb][pick(&g->r, nspare[sb])];
            unsigned alt    = add_pay(g, w->pay[s->pay].step);
            if(alt != NONE)
            {
                w->pay[alt] = w->pay[s->pay];
                unsigned f;
                if(w->level == LV_BEGIN)
                    f = add_node(g, sb, d, N_TEXT, "spare_key.txt");
                else
                {
                    // Found with grep: the word admin is always offered.
                    f = add_node(g, sb, d, N_LOG, "auth.log");
                    if(f != NONE)
                        w->node[f].arg = (uint8_t)decoy;
                }
                if(f != NONE)
                    w->node[f].pay = (uint8_t)alt;
            }
        }
    }

    // False leads: an old login that no longer works, or a note that
    // sends you to a folder with nothing in it.
    unsigned leads = w->level == LV_BEGIN ? 1 : 2;
    for(unsigned k = 0; k < leads; k++)
    {
        unsigned b = pick(&g->r, w->nboxes);
        if(!nspare[b])
            continue;
        unsigned d = spare[b][pick(&g->r, nspare[b])];
        if(w->nboxes > 1 && w->nstale < 2 && pick(&g->r, 2))
        {
            // Same box name as a real one, but an old user and port.
            unsigned to = 1 + pick(&g->r, w->nboxes - 1);
            char num[8];
            unsigned port = w->box[to].port + 1 + pick(&g->r, 9);
            cl_num(num, sizeof num, port, 1);
            char* l = w->stale[w->nstale];
            cl_copy(l, sizeof w->stale[0], "-p ");
            cl_cat(l, sizeof w->stale[0], num);
            cl_cat(l, sizeof w->stale[0], " ");
            const char* u = users[pick(&g->r, 8)];
            if(!strcmp(u, w->box[to].user))
                u = "old";
            cl_cat(l, sizeof w->stale[0], u);
            cl_cat(l, sizeof w->stale[0], "@");
            cl_cat(l, sizeof w->stale[0], w->box[to].host);
            static const char* const names[] = {"creds.bak", "old_login.txt",
                                                ".login.old"};
            unsigned f = add_node(g, b, d, N_TEXT, names[pick(&g->r, 3)]);
            if(f != NONE)
            {
                char line[24];
                cl_copy(line, sizeof line, "ssh ");
                cl_cat(line, sizeof line, l);
                text(&w->node[f], "Login, still good?", line, NULL);
                w->node[f].lead = w->nstale;
                w->nstale++;
            }
            continue;
        }
        // A note pointing at another empty folder on the same box.
        if(nspare[b] < 2)
            continue;
        unsigned to = spare[b][pick(&g->r, nspare[b])];
        if(to == d)
            continue;
        char path[40];
        cl_path(w, to, path, sizeof path);
        static const char* const names[] = {"moved.txt", "where.txt", "tip.txt"};
        unsigned f = add_node(g, b, d, N_TEXT, names[pick(&g->r, 3)]);
        if(f != NONE)
            text(&w->node[f], "Moved the files to", path, NULL);
    }
}

// ------------------------------------------------------------------ forensics
// You're on a laptop seized from the attacker. A short look round finds the
// evidence, then each file gives up one layer: a piece of the story and the
// next file. The last layer shows what they took.
enum
{
    FU_IMG,    // exiftool on a photo
    FU_BIN,    // strings on a binary
    FU_HUGE,   // strings | grep on a memory dump
    FU_FAKE,   // file shows a "photo" is a zip, then unzip
    FU_HEADER, // xxd -r fixes a wiped header, then exiftool
    FU_B64,    // base64 -d
    FU_CARVE,  // binwalk -e pulls a file out of a photo, then cat
    FU_PCAP,   // tshark with the right filter
    FU_DISK,   // fls finds a deleted file, icat brings it back
    FUNITS
};

static const char* const handles[] = {"rook", "vex", "moth", "kade", "nyx", "jinx"};
static const char* const protos[]  = {"dns", "http", "ftp", "smb"};

// Steps each unit adds.
static unsigned unit_steps(unsigned u)
{
    return u == FU_FAKE || u == FU_HEADER || u == FU_DISK ? 2 : 1;
}

static void unit_kinds(unsigned u, uint8_t* k)
{
    static const uint8_t first[FUNITS]  = {S_IMG,  S_BIN,    S_HUGE,  S_FTYPE, S_HEADER,
                                           S_B64,  S_CARVE,  S_PCAP,  S_FLS};
    static const uint8_t second[FUNITS] = {NONE,  NONE, NONE,  S_ZIP, S_IMG,
                                           NONE,  NONE, NONE,  S_ICAT};
    // binwalk is one step (extract and read); a fixed picture then needs
    // exiftool; a fake photo then needs unzip.
    k[0] = first[u];
    k[1] = second[u];
}

// The pointer from one layer to the next: where it is and a nudge.
static void fpoint(Gen* g, ClPay* p, unsigned next, bool nudge)
{
    ClWorld* w = g->w;
    const ClStep* s = &w->step[next];
    const ClStep* was = next ? &w->step[next - 1] : NULL;
    char path[40];
    // The second half of a pair works on the same file.
    if(was && s->node != NONE && was->node != NONE &&
       (s->kind == S_ZIP || s->kind == S_ICAT || (s->kind == S_IMG && was->kind == S_HEADER)))
    {
        if(s->kind == S_ZIP)
        {
            say(p, "A zip in disguise.");
            say(p, "Open it up.");
        }
        else if(s->kind == S_IMG)
            say(p, "Read its metadata.");
        else
        {
            say2(p, "Deleted: inode ", w->res[s->res].label);
            say(p, "Get it back.");
            grant(p, G_RES, s->res);
        }
        return;
    }
    if(s->dir != NONE)
    {
        cl_path(w, s->dir, path, sizeof path);
        p->dir = s->dir;
        p->box = s->box;
        cl_copy(p->path, sizeof p->path, path);
        say(p, pick(&g->r, 2) ? "Look in" : "Next is in");
        say(p, path);
    }
    unsigned shown = s->node;
    if(s->kind == S_CARVE)
        shown = w->node[s->node].arg; // the carrier photo
    if(shown != NONE)
        say(p, w->node[shown].name);
    switch(s->kind)
    {
        case S_HUGE:
            say2(p, "grep it for ", w->res[s->res].label);
            grant(p, G_RES, s->res);
            break;
        case S_PCAP:
            say2(p, "They used ", protos[w->node[s->node].arg]);
            break;
        case S_IMG:
            if(nudge)
                say(p, "Photos keep notes.");
            break;
        case S_BIN:
            if(nudge)
                say(p, "Binaries hide text.");
            break;
        case S_FTYPE:
            if(nudge)
                say(p, "Its name lies.");
            break;
        case S_HEADER:
            if(nudge)
                say(p, "It won't open.");
            break;
        case S_B64:
            if(nudge)
                say(p, "It's encoded.");
            break;
        case S_CARVE:
            if(nudge)
                say(p, "Heavy for a photo.");
            break;
        case S_FLS:
            if(nudge)
                say(p, "They deleted things.");
            break;
        default:
            break;
    }
}

static void forensics(Gen* g, unsigned level)
{
    ClWorld* w = g->w;
    static const uint32_t base = (1u << U_LS) | (1u << U_CD) | (1u << U_CAT) | (1u << U_PWD);
    static const uint32_t starts[LEVELS] = {
        base,
        base | (1u << U_EXIF) | (1u << U_STRINGS),
        base | (1u << U_EXIF) | (1u << U_STRINGS) | (1u << U_FILE) | (1u << U_UNZIP) |
            (1u << U_GREP) | (1u << U_PIPE) | (1u << U_LSA),
        base | (1u << U_EXIF) | (1u << U_STRINGS) | (1u << U_FILE) | (1u << U_UNZIP) |
            (1u << U_GREP) | (1u << U_PIPE) | (1u << U_LSA) | (1u << U_XXD) |
            (1u << U_BASE64) | (1u << U_BINWALK),
        base | (1u << U_EXIF) | (1u << U_STRINGS) | (1u << U_FILE) | (1u << U_UNZIP) |
            (1u << U_GREP) | (1u << U_PIPE) | (1u << U_LSA) | (1u << U_XXD) |
            (1u << U_BASE64) | (1u << U_BINWALK)};
    w->start_unlocks = starts[level];
    w->target_kind   = T_PLAIN;
    w->target_unlock = NONE;
    w->shape         = SH_SPREAD;
    w->nboxes        = 1;
    make_box(g, 0, "seized", handles[pick(&g->r, 6)]);

    // Which layers, in what order: the level's own tools always, then a
    // few from easier levels, shuffled.
    uint8_t units[8];
    unsigned nu = 0;
    switch(level)
    {
        case LV_NOOB:
            units[nu++] = FU_IMG;
            units[nu++] = FU_BIN;
            break;
        case LV_BEGIN:
        {
            units[nu++] = FU_FAKE;
            units[nu++] = FU_HUGE;
            uint8_t more[2] = {FU_IMG, FU_BIN};
            shuffle(g, more, 2);
            unsigned extra = 1 + pick(&g->r, 2);
            for(unsigned i = 0; i < extra; i++)
                units[nu++] = more[i];
            break;
        }
        case LV_INTER:
        {
            units[nu++] = FU_HEADER;
            units[nu++] = FU_B64;
            units[nu++] = FU_CARVE;
            uint8_t more[4] = {FU_FAKE, FU_HUGE, FU_IMG, FU_BIN};
            shuffle(g, more, 4);
            units[nu++] = more[0];
            break;
        }
        default:
        {
            units[nu++] = FU_PCAP;
            units[nu++] = FU_DISK;
            uint8_t more[7] = {FU_FAKE, FU_HUGE, FU_IMG, FU_BIN, FU_HEADER, FU_B64, FU_CARVE};
            shuffle(g, more, 7);
            unsigned extra = level == LV_FSOC ? 3 + pick(&g->r, 2) : 2;
            for(unsigned i = 0; i < extra; i++)
                units[nu++] = more[i];
            break;
        }
    }
    if(level != LV_NOOB)
        shuffle(g, units, nu);
    // Keep within MAX_STEPS: the start note plus every unit's steps.
    unsigned total = 1;
    for(unsigned i = 0; i < nu; i++)
        total += unit_steps(units[i]);
    while(total > MAX_STEPS && nu > 2)
        total -= unit_steps(units[--nu]);

    uint8_t kinds[MAX_STEPS];
    uint8_t unit_of[MAX_STEPS];
    unsigned n = 0;
    kinds[n]     = S_NOTE;
    unit_of[n++] = NONE;
    for(unsigned i = 0; i < nu; i++)
    {
        uint8_t k[2];
        unit_kinds(units[i], k);
        kinds[n] = k[0];
        unit_of[n++] = units[i];
        if(k[1] != NONE)
        {
            kinds[n]     = k[1];
            unit_of[n++] = units[i];
        }
    }
    w->nsteps = (uint8_t)n;

    // Pass 1: where each layer lives, and its files.
    unsigned dir = w->box[0].home, max_depth = 3;
    unsigned nwords = 0, decoy = add_res(g, R_WORD, "error");
    w->res[decoy].known = true;
    for(unsigned i = 0; i < n; i++)
    {
        ClStep* s = &w->step[i];
        s->kind   = kinds[i];
        s->node   = NONE;
        s->res    = NONE;
        s->unlock = NONE;
        s->box    = 0;
        s->pay    = (uint8_t)add_pay(g, i);
        bool same = i > 0 && unit_of[i] != NONE && unit_of[i] == unit_of[i - 1];
        if(i > 0 && !same && (i == 1 || pick(&g->r, 5) < 3))
        {
            unsigned d = new_dir(g, 0, max_depth);
            if(d != NONE)
                dir = d;
        }
        s->dir = (uint8_t)dir;
        static const char* const pics[]  = {"lobby.jpg", "badge.jpg", "door.jpg", "van.jpg"};
        static const char* const fakes[] = {"cat.jpg", "beach.jpg", "cv.pdf", "song.mp3"};
        static const char* const bins[]  = {"notes.bin", "tool.bin", "cfg.bin"};
        switch(s->kind)
        {
            case S_NOTE:
                s->node = (uint8_t)add_node(g, 0, dir, N_TEXT, "start.txt");
                break;
            case S_IMG:
                if(same) // the fixed picture from the step before
                    s->node = w->step[i - 1].node;
                else
                    s->node = (uint8_t)add_node(g, 0, dir, N_IMG, pics[pick(&g->r, 4)]);
                break;
            case S_BIN:
                s->node = (uint8_t)add_node(g, 0, dir, N_BIN, bins[pick(&g->r, 3)]);
                break;
            case S_HUGE:
                s->res  = (uint8_t)add_res(g, R_WORD, words[nwords++ % 6]);
                s->node = (uint8_t)add_node(g, 0, dir, N_BIN, "mem.dmp");
                w->node[s->node].flags |= NF_HUGE;
                w->node[s->node].arg = s->res;
                break;
            case S_FTYPE:
            {
                s->node = (uint8_t)add_node(g, 0, dir, N_ZIP, fakes[pick(&g->r, 4)]);
                s->res  = (uint8_t)add_res(g, R_TYPE, "");
                w->res[s->res].node = s->node;
                w->res[s->res].pay  = s->pay;
                break;
            }
            case S_ZIP:
            {
                unsigned z = w->step[i - 1].node;
                s->node    = (uint8_t)add_node(g, 0, dir, N_TEXT, "plan.txt");
                w->node[s->node].flags |= NF_PACKED;
                w->node[s->node].arg = (uint8_t)z;
                break;
            }
            case S_HEADER:
                s->node = (uint8_t)add_node(g, 0, dir, N_BADPNG, "scan.png");
                s->res  = (uint8_t)add_res(g, R_PATCH, "");
                w->res[s->res].node = s->node;
                w->res[s->res].pay  = s->pay;
                break;
            case S_B64:
                s->node = (uint8_t)add_node(g, 0, dir, N_B64, "key.b64");
                break;
            case S_CARVE:
            {
                unsigned c = add_node(g, 0, dir, N_IMG, "wallpaper.jpg");
                s->node    = (uint8_t)add_node(g, 0, dir, N_TEXT, "inside.txt");
                w->node[s->node].flags |= NF_PACKED;
                w->node[s->node].arg = (uint8_t)c;
                break;
            }
            case S_PCAP:
                s->node = (uint8_t)add_node(g, 0, dir, N_PCAP, "net.pcap");
                w->node[s->node].arg = (uint8_t)pick(&g->r, 4);
                break;
            case S_FLS:
                s->node = (uint8_t)add_node(g, 0, dir, N_DISK, "usb.img");
                break;
            case S_ICAT:
            {
                char num[6];
                cl_num(num, sizeof num, 11 + pick(&g->r, 80), 1);
                s->node = w->step[i - 1].node;
                s->res  = (uint8_t)add_res(g, R_INODE, num);
                w->res[s->res].pay = s->pay;
                break;
            }
        }
        // Pay sits on the node unless a tool shows it from a resource.
        if(s->node != NONE && s->kind != S_FTYPE && s->kind != S_HEADER &&
           s->kind != S_ICAT)
            w->node[s->node].pay = s->pay;
        uint32_t need = needs(s->kind, false) & ~w->start_unlocks;
        for(unsigned u = 0; u < UNLOCKS; u++)
            if(need & (1u << u))
                s->unlock = (uint8_t)u;
    }
    w->target = w->step[n - 1].node;

    // Pass 2: the story in each layer, then the way to the next.
    static const char* const story[STEP_KINDS] = {
        [S_NOTE]   = "Seized at 06:10.",
        [S_IMG]    = "Shot at 02:14 AM.",
        [S_BIN]    = "todo: wipe the logs",
        [S_HUGE]   = "copy started 03:10",
        [S_FTYPE]  = "Not a photo at all.",
        [S_ZIP]    = "Step 1: get inside.",
        [S_HEADER] = "They wiped it.",
        [S_B64]    = "Hidden in base64.",
        [S_CARVE]  = "Tucked in a photo.",
        [S_PCAP]   = "Uploaded at 03:20.",
        [S_FLS]    = "r/r * : deleted",
        [S_ICAT]   = "Their exit plan."};
    for(unsigned i = 0; i < n; i++)
    {
        ClStep* s = &w->step[i];
        ClPay* p  = &w->pay[s->pay];
        if(s->kind == S_FLS)
        {
            // fls lists the deleted file with its inode number.
            char line[24];
            const ClStep* nx = &w->step[i + 1];
            cl_copy(line, sizeof line, "r/r * ");
            cl_cat(line, sizeof line, w->res[nx->res].label);
            cl_cat(line, sizeof line, ": exit.txt");
            say(p, line);
        }
        else if(story[s->kind])
            say(p, story[s->kind]);
        if(i + 1 < n)
        {
            fpoint(g, p, i + 1, level <= LV_BEGIN);
            continue;
        }
        // The last layer: what they took.
        say(p, "They took this:");
        intel(g, p);
    }
    place_kits(g, n, false);

    // Red herrings: files whose names lie, and tools that find nothing.
    static const uint8_t lies[LEVELS] = {1, 2, 3, 3, 4};
    for(unsigned k = 0; k < lies[level]; k++)
    {
        unsigned at = w->step[pick(&g->r, n)].dir;
        unsigned f  = NONE;
        switch(pick(&g->r, 4))
        {
            case 0: // a "photo" that's just text
                f = child_named(w, at, "selfie.jpg") ? NONE : add_node(g, 0, at, N_TEXT, "selfie.jpg");
                if(f != NONE)
                    text(&w->node[f], "Grocery list:", "milk, eggs", NULL);
                break;
            case 1: // a "zip" that's a photo
                f = child_named(w, at, "backup.zip") ? NONE : add_node(g, 0, at, N_IMG, "backup.zip");
                break;
            case 2: // a binary with nothing in it
                f = child_named(w, at, "driver.bin") ? NONE : add_node(g, 0, at, N_BIN, "driver.bin");
                break;
            default: // a "capture" that's just text
                f = child_named(w, at, "old.pcap") ? NONE : add_node(g, 0, at, N_TEXT, "old.pcap");
                if(f != NONE)
                    text(&w->node[f], "Saved for later.", NULL, NULL);
                break;
        }
        (void)f;
    }
    // Plain clutter.
    static const uint8_t clutter[LEVELS] = {1, 2, 3, 3, 3};
    for(unsigned k = 0; k < clutter[level]; k++)
    {
        unsigned d = new_dir(g, 0, max_depth);
        if(d == NONE)
            break;
        filler(g, 0, d);
    }
}

void cl_generate_in(ClWorld* w, unsigned category, unsigned level, uint32_t seed)
{
    if(category != CAT_FORENSICS)
    {
        cl_generate(w, level, seed);
        return;
    }
    memset(w, 0, sizeof *w);
    Gen gen = {w, seed ? seed : 1};
    Gen* g  = &gen;
    for(unsigned i = 0; i < 4; i++)
        cl_rand(&g->r);
    w->seed     = seed;
    w->category = CAT_FORENSICS;
    w->level    = (uint8_t)(level < LEVELS ? level : LV_NOOB);
    w->theme    = (uint8_t)pick(&g->r, THEMES);
    w->target   = NONE;
    memset(w->kit_of, NONE, sizeof w->kit_of);
    forensics(g, w->level);
}
