// SPDX-License-Identifier: MIT
// The simulated shell: which commands exist, what each slot can hold,
// and what running a command prints. Nothing here touches a real system.
#include "cl.h"
#include <string.h>

static const char* const labels[CMDS] = {
    "ls",   "cd",        "cat", "pwd",     "ssh", "exit", "grep",
    "strings", "exiftool", "unzip", "echo", "base64 -d", "git", "curl -I",
    "nc",   "sudo",      "gcc", "./",      "wget", "nmap", "searchsploit",
    "file", "xxd",       "binwalk", "tshark -r", "fls", "icat"};
static const uint8_t cmd_unlock[CMDS] = {
    U_LS,   U_CD,     U_CAT,    U_PWD, U_SSH, U_SSH, U_GREP,
    U_STRINGS, U_EXIF, U_UNZIP, U_ECHO, U_BASE64, U_GIT, U_CURL,
    U_NC,   U_SUDO,   U_GCC,    U_GCC, U_WGET, U_NMAP, U_SPLOIT,
    U_FILE, U_XXD,    U_BINWALK, U_TSHARK, U_TSK, U_TSK};

static const char* const unlock_names[UNLOCKS] = {
    "ls",    "cd",    "cat",    "pwd",    "ssh",  "ls -a", "grep",
    "strings", "exiftool", "unzip", "echo", "ls -la", "pipe |", "base64",
    "git",   "curl",  "nc",     "sudo",   "gcc",  "wget", "nmap", "searchsploit",
    "file",  "xxd",   "binwalk", "tshark", "fls/icat"};
static const char* const unlock_info[UNLOCKS] = {
    "Lists files",          "Changes folder",      "Prints a file",
    "Shows where you are",  "Logs into a box",     "Shows hidden files",
    "Finds lines in files", "Reads text in binary", "Reads photo metadata",
    "Opens zip archives",   "Prints text, vars",   "Shows dates, owners",
    "Feeds one cmd to next", "Decodes base64",     "Reads repo history",
    "Reads web headers",    "Talks to a service",  "Runs as root",
    "Compiles C code",      "Downloads a file",    "Lists a box's ports",
    "Finds known exploits", "Tells a file's type", "Shows and fixes bytes",
    "Finds files in files", "Filters a capture",  "Undeletes files"};

static const char* const help[CMDS][4] = {
    {"ls [OPTION]", "Lists files here.", "-a adds hidden ones.", "E.g. ls -a"},
    {"cd DIR", "Moves into a folder.", ".. up, ~ home, / top", "E.g. cd logs"},
    {"cat FILE", "Prints a text file.", "Add | to pipe it on.", "E.g. cat memo.txt"},
    {"pwd", "Prints the folder", "you are in now.", "E.g. pwd"},
    {"ssh -p PORT USER@BOX", "Logs into another", "box you have a", "login for."},
    {"exit", "Closes this ssh", "session and goes", "back a box."},
    {"grep WORD FILE", "Prints only the", "lines with WORD.", "E.g. grep ROUTE x"},
    {"strings FILE", "Prints readable text", "hidden in a binary.", "E.g. strings a.bin"},
    {"exiftool FILE", "Prints a photo's", "metadata, like its", "comment field."},
    {"unzip FILE", "Extracts a zip into", "this folder.", "E.g. unzip old.zip"},
    {"echo TEXT", "Prints text or a", "variable like $HOME", "E.g. echo $USER"},
    {"base64 -d FILE", "Decodes base64 text.", "Also: cat F | base64", "-d after a pipe"},
    {"git SUBCOMMAND", "status log show diff", "branch, checkout B", "Run inside a repo."},
    {"curl -I URL", "Asks a web server", "for its headers", "only."},
    {"nc HOST PORT", "Connects to a raw", "service and prints", "what it says."},
    {"sudo -l / sudo CMD", "-l lists what you", "may run as root.", "E.g. sudo cat F"},
    {"gcc FILE.c -o NAME", "Compiles C source", "into a program.", "Run it with ./NAME"},
    {"./PROGRAM FILE", "Runs a program in", "this folder.", "E.g. ./decoder x"},
    {"wget URL", "Downloads a file", "into this folder.", "E.g. wget http://x"},
    {"nmap HOST", "Lists the open ports", "and what runs on", "them. E.g. nmap vault"},
    {"searchsploit NAME", "Looks a service and", "version up in a list", "of known holes."},
    {"file FILE", "Says what a file", "really is, whatever", "its name claims."},
    {"xxd -l 16 / -r FILE", "-l 16 shows the first", "bytes in hex. -r", "writes a fixed dump."},
    {"binwalk [-e] FILE", "Finds files hidden", "inside a file. -e", "pulls them out."},
    {"tshark -r F -Y PROTO", "Reads a capture and", "shows one kind of", "traffic, like ftp."},
    {"fls IMAGE", "Lists files in a", "disk image, even", "deleted ones (*)."},
    {"icat IMAGE INODE", "Prints a file from a", "disk image by its", "number, deleted too."}};

const char* cl_help(unsigned cmd, unsigned line)
{
    return cmd < CMDS && line < 4 ? help[cmd][line] : NULL;
}
const char* cl_unlock_name(unsigned u)
{
    return u < UNLOCKS ? unlock_names[u] : "";
}
const char* cl_unlock_info(unsigned u)
{
    return u < UNLOCKS ? unlock_info[u] : "";
}
const char* cl_level_name(unsigned level)
{
    static const char* const n[LEVELS] = {"Cyber Noob", "Beginner", "Intermediate",
                                          "Advanced", "F Society"};
    return level < LEVELS ? n[level] : "";
}

// ------------------------------------------------------------------ state
void cl_begin(const ClWorld* w, ClPlay* p)
{
    memset(p, 0, sizeof *p);
    p->unlocks = w->start_unlocks;
    for(unsigned b = 0; b < w->nboxes; b++)
        p->cwd[b] = w->box[b].home;
    p->visited    = 1;
    p->new_unlock = NONE;
}

static bool has(const ClPlay* p, unsigned u)
{
    return (p->unlocks >> u) & 1u;
}

static bool present(const ClWorld* w, const ClPlay* p, unsigned i)
{
    const ClNode* n = &w->node[i];
    if(n->flags & (NF_PACKED | NF_REMOTE))
        return false;
    if((n->flags & NF_DEV) && !(w->repo.on_dev))
        return false;
    (void)p;
    return true;
}

// ------------------------------------------------------------------ options
typedef struct
{
    unsigned n;
    const char* label[MAX_OPTIONS];
    uint8_t id[MAX_OPTIONS];
} Opts;

static void opt(Opts* o, const char* label, unsigned id)
{
    if(o->n < MAX_OPTIONS)
    {
        o->label[o->n] = label;
        o->id[o->n++]  = (uint8_t)id;
    }
}

enum
{
    P_NONE,
    P_GREP,
    P_B64
};
enum
{
    GIT_STATUS,
    GIT_LOG,
    GIT_SHOW,
    GIT_DIFF,
    GIT_BRANCH,
    GIT_CHECKOUT
};
enum
{
    ECHO_USER = 200,
    ECHO_HOME,
    DIR_UP,
    DIR_HOME,
    DIR_ROOT,
    SUDO_L,
    SUDO_CAT,
    BR_MAIN,
    BR_DEV,
    LS_PLAIN,
    LS_A,
    LS_LA,
    MODE_VIEW,
    MODE_FIX,
    INODE_DUD,
    STALE_LOGIN, // + stale login index
    DIR_PATH = STALE_LOGIN + 2 // + payload index
};

// Capture filters tshark offers, by name.
static const char* const filters[4] = {"-Y dns", "-Y http", "-Y ftp", "-Y smb"};

static void commands(const ClWorld* w, const ClPlay* p, Opts* o)
{
    o->n = 0;
    for(unsigned c = 0; c < CMDS; c++)
    {
        if(!has(p, cmd_unlock[c]))
            continue;
        if(c == C_EXIT && !p->depth)
            continue;
        opt(o, labels[c], c);
    }
    (void)w;
}

static void files(const ClWorld* w, const ClPlay* p, Opts* o, bool dirs)
{
    unsigned cwd = p->cwd[p->box];
    for(unsigned i = 0; i < w->nnodes; i++)
    {
        const ClNode* n = &w->node[i];
        if(n->parent != cwd || n->box != p->box || !(n->flags & NF_SEEN) ||
           !present(w, p, i) || (n->kind == N_DIR) != dirs)
            continue;
        opt(o, n->name, i);
    }
}

static bool pipeable(unsigned cmd)
{
    return cmd == C_CAT || cmd == C_STRINGS || cmd == C_ECHO;
}

static unsigned cmd_of(const ClWorld* w, const ClPlay* p, const uint8_t* sel)
{
    Opts o;
    commands(w, p, &o);
    return sel[0] < o.n ? o.id[sel[0]] : CMDS;
}

static void build(const ClWorld* w,
                  const ClPlay* p,
                  const uint8_t* sel,
                  unsigned slot,
                  Opts* o)
{
    o->n = 0;
    if(slot == 0)
    {
        commands(w, p, o);
        return;
    }
    unsigned cmd = cmd_of(w, p, sel);
    // The pipe slot comes right after a command's last normal slot.
    unsigned base = 0;
    switch(cmd)
    {
        case C_LS:
            opt(o, "", LS_PLAIN);
            if(has(p, U_LSA))
                opt(o, "-a", LS_A);
            if(has(p, U_LSLA))
                opt(o, "-la", LS_LA);
            return;
        case C_CD:
            files(w, p, o, true);
            if(w->node[p->cwd[p->box]].parent != NONE)
                opt(o, "..", DIR_UP);
            opt(o, "~", DIR_HOME);
            opt(o, "/", DIR_ROOT);
            // Full paths you've been told about, like "cd /srv/ops".
            for(unsigned i = 0; i < w->npays; i++)
            {
                const ClPay* y = &w->pay[i];
                if((p->seen_pay >> i & 1u) && y->dir != NONE && y->box == p->box &&
                   y->dir != p->cwd[p->box])
                    opt(o, y->path, DIR_PATH + i);
            }
            return;
        case C_SSH:
            for(unsigned b = 0; b < w->nboxes; b++)
                if(w->box[b].known && b != p->box && b)
                    opt(o, w->box[b].login, b);
            for(unsigned i = 0; i < w->nstale; i++)
                if(w->stale_known >> i & 1u)
                    opt(o, w->stale[i], STALE_LOGIN + i);
            return;
        case C_GREP:
            if(slot == 1)
            {
                for(unsigned r = 0; r < w->nres; r++)
                    if(w->res[r].kind == R_WORD && w->res[r].known)
                        opt(o, w->res[r].label, r);
            }
            else
                files(w, p, o, false);
            return;
        case C_ECHO:
            base = 1;
            if(slot == 1)
            {
                opt(o, "$USER", ECHO_USER);
                opt(o, "$HOME", ECHO_HOME);
                for(unsigned r = 0; r < w->nres; r++)
                    if(w->res[r].kind == R_VAR && w->res[r].known)
                        opt(o, w->res[r].label, r);
                return;
            }
            break;
        case C_CAT:
        case C_STRINGS:
        case C_EXIF:
        case C_UNZIP:
        case C_BASE64:
            base = 1;
            if(slot == 1)
            {
                files(w, p, o, false);
                return;
            }
            break;
        case C_GIT:
            if(slot == 1)
            {
                static const char* const sub[] = {"status", "log",    "show",
                                                  "diff",   "branch", "checkout"};
                for(unsigned i = 0; i < 6; i++)
                    opt(o, sub[i], i);
            }
            else
            {
                opt(o, "main", BR_MAIN);
                if(w->repo.dev && w->repo.branch_known)
                    opt(o, "dev", BR_DEV);
            }
            return;
        case C_CURL:
        case C_WGET:
            for(unsigned r = 0; r < w->nres; r++)
                if(w->res[r].known &&
                   w->res[r].kind == (cmd == C_CURL ? R_URL : R_FILE))
                    opt(o, w->res[r].label, r);
            return;
        case C_NC:
        case C_NMAP:
        case C_SPLOIT:
        {
            unsigned kind = cmd == C_NC ? R_SVC : cmd == C_NMAP ? R_HOST : R_VULN;
            for(unsigned r = 0; r < w->nres; r++)
                if(w->res[r].known && w->res[r].kind == kind)
                    opt(o, w->res[r].label, r);
            return;
        }
        case C_FILE:
        case C_FLS:
            files(w, p, o, false);
            return;
        case C_XXD:
        case C_BINWALK:
            if(slot == 1)
            {
                if(cmd == C_XXD)
                {
                    opt(o, "-l 16", MODE_VIEW);
                    opt(o, "-r", MODE_FIX);
                }
                else
                {
                    opt(o, "", MODE_VIEW);
                    opt(o, "-e", MODE_FIX);
                }
            }
            else
                files(w, p, o, false);
            return;
        case C_TSHARK:
            if(slot == 1)
                files(w, p, o, false);
            else
                for(unsigned i = 0; i < 4; i++)
                    opt(o, filters[i], i);
            return;
        case C_ICAT:
            if(slot == 1)
                files(w, p, o, false);
            else
            {
                opt(o, "3", INODE_DUD);
                for(unsigned r = 0; r < w->nres; r++)
                    if(w->res[r].known && w->res[r].kind == R_INODE)
                        opt(o, w->res[r].label, r);
            }
            return;
        case C_SUDO:
            if(slot == 1)
            {
                opt(o, "-l", SUDO_L);
                if(p->sudo_known)
                    opt(o, "cat", SUDO_CAT);
            }
            else
                files(w, p, o, false);
            return;
        case C_GCC:
        {
            unsigned cwd = p->cwd[p->box];
            for(unsigned i = 0; i < w->nnodes; i++)
                if(w->node[i].kind == N_SRC && w->node[i].parent == cwd &&
                   w->node[i].box == p->box && (w->node[i].flags & NF_SEEN) &&
                   present(w, p, i))
                    opt(o, w->node[i].name, i);
            return;
        }
        case C_RUN:
            if(slot == 1)
            {
                unsigned cwd = p->cwd[p->box];
                for(unsigned i = 0; i < w->nnodes; i++)
                    if(w->node[i].kind == N_EXE && w->node[i].parent == cwd &&
                       w->node[i].box == p->box &&
                       (w->node[i].flags & NF_SEEN) && present(w, p, i))
                        opt(o, w->node[i].name, i);
            }
            else
                files(w, p, o, false);
            return;
        default:
            return;
    }
    if(!pipeable(cmd) || !has(p, U_PIPE))
        return;
    if(slot == base + 1)
    {
        opt(o, "", P_NONE);
        if(cmd != C_ECHO)
            opt(o, "| grep", P_GREP);
        if(cmd != C_STRINGS && has(p, U_BASE64))
            opt(o, "| base64 -d", P_B64);
    }
    else if(slot == base + 2)
    {
        for(unsigned r = 0; r < w->nres; r++)
            if(w->res[r].kind == R_WORD && w->res[r].known)
                opt(o, w->res[r].label, r);
    }
}

unsigned cl_slots(const ClWorld* w, const ClPlay* p, const uint8_t* sel)
{
    unsigned cmd = cmd_of(w, p, sel);
    switch(cmd)
    {
        case C_LS:
            return has(p, U_LSA) || has(p, U_LSLA) ? 2 : 1;
        case C_PWD:
        case C_EXIT:
            return 1;
        case C_GREP:
        case C_RUN:
        case C_XXD:
        case C_BINWALK:
        case C_TSHARK:
        case C_ICAT:
            return 3;
        case C_GIT:
        {
            Opts o;
            build(w, p, sel, 1, &o);
            return sel[1] < o.n && o.id[sel[1]] == GIT_CHECKOUT ? 3 : 2;
        }
        case C_SUDO:
            return sel[1] == 1 ? 3 : 2;
        case C_CAT:
        case C_STRINGS:
        case C_ECHO:
            if(!has(p, U_PIPE))
                return 2;
            {
                Opts o;
                build(w, p, sel, 2, &o);
                if(sel[2] < o.n && o.id[sel[2]] == P_GREP)
                    return 4;
            }
            return 3;
        case CMDS:
            return 1;
        default:
            return 2;
    }
}

unsigned cl_options(const ClWorld* w,
                    const ClPlay* p,
                    const uint8_t* sel,
                    unsigned slot,
                    const char** out,
                    unsigned max)
{
    Opts o;
    build(w, p, sel, slot, &o);
    unsigned n = o.n < max ? o.n : max;
    for(unsigned i = 0; i < n; i++)
        out[i] = o.label[i];
    return o.n;
}

static unsigned id_at(const ClWorld* w,
                      const ClPlay* p,
                      const uint8_t* sel,
                      unsigned slot)
{
    Opts o;
    build(w, p, sel, slot, &o);
    return sel[slot] < o.n ? o.id[sel[slot]] : NONE;
}

void cl_command_text(const ClWorld* w,
                     const ClPlay* p,
                     const uint8_t* sel,
                     char* buf,
                     unsigned size)
{
    unsigned slots = cl_slots(w, p, sel);
    buf[0]         = 0;
    unsigned cmd   = cmd_of(w, p, sel);
    for(unsigned s = 0; s < slots; s++)
    {
        Opts o;
        build(w, p, sel, s, &o);
        const char* l = sel[s] < o.n ? o.label[sel[s]] : "?";
        if(!*l)
            continue;
        if(s && !(cmd == C_RUN && s == 1))
            cl_cat(buf, size, " ");
        cl_cat(buf, size, l);
        if(cmd == C_GCC && s == 1)
        {
            // gcc decoder.c -o decoder
            char out[16];
            cl_copy(out, sizeof out, l);
            char* dot = strrchr(out, '.');
            if(dot)
                *dot = 0;
            cl_cat(buf, size, " -o ");
            cl_cat(buf, size, out);
        }
    }
}

// ------------------------------------------------------------------ output
typedef struct
{
    ClLine* line;
    unsigned n, max;
} Out;

static void put(Out* o, const char* s)
{
    if(strlen(s) <= CL_COLS)
    {
        if(o->n < o->max)
            cl_copy(o->line[o->n++], sizeof o->line[0], s);
        return;
    }
    o->n += cl_wrap(s, "", "", o->line + o->n, o->max - o->n);
}

static void put2(Out* o, const char* a, const char* b)
{
    char buf[48];
    cl_copy(buf, sizeof buf, a);
    cl_cat(buf, sizeof buf, b);
    put(o, buf);
}

static void reveal(const ClWorld* w, ClPlay* p, Out* o, unsigned pay)
{
    if(pay == NONE)
        return;
    const ClPay* y = &w->pay[pay];
    for(unsigned i = 0; i < y->n; i++)
        put(o, y->line[i]);
    for(unsigned g = 0; g < 2; g++)
    {
        unsigned arg = y->grant[g][1];
        switch(y->grant[g][0])
        {
            case G_LOGIN:
                ((ClWorld*)w)->box[arg].known = true;
                break;
            case G_RES:
                ((ClWorld*)w)->res[arg].known = true;
                break;
            default:
                break;
        }
    }
    p->seen_pay |= 1u << pay;
    if(y->step + 1u > p->progress)
    {
        p->progress       = (uint8_t)(y->step + 1);
        p->since_progress = 0;
        p->progressed     = true;
    }
    if(y->final)
        p->won = true;
}

static void listing(ClWorld* w, ClPlay* p, Out* o, unsigned mode)
{
    unsigned cwd = p->cwd[p->box];
    char row[64] = "";
    unsigned shown = 0;
    for(unsigned i = 0; i < w->nnodes; i++)
    {
        ClNode* n = &w->node[i];
        if(n->parent != cwd || n->box != p->box || !present(w, p, i))
            continue;
        if((n->flags & NF_HIDDEN) && mode == LS_PLAIN)
            continue;
        n->flags |= NF_SEEN;
        if(i == w->target)
            p->target_seen = true;
        shown++;
        char name[18];
        cl_copy(name, sizeof name, n->name);
        if(n->kind == N_DIR)
            cl_cat(name, sizeof name, "/");
        if(mode == LS_LA)
        {
            char day[4], line[32];
            cl_num(day, sizeof day, n->day, 2);
            cl_copy(line, sizeof line, day);
            cl_cat(line, sizeof line, n->flags & NF_ROOT  ? " --- "
                                      : n->kind == N_DIR ? " dir "
                                                         : " rw- ");
            cl_cat(line, sizeof line, name);
            put(o, line);
            continue;
        }
        if(row[0] && strlen(row) + 2 + strlen(name) > CL_COLS)
        {
            put(o, row);
            row[0] = 0;
        }
        if(row[0])
            cl_cat(row, sizeof row, "  ");
        cl_cat(row, sizeof row, name);
    }
    if(row[0])
        put(o, row);
    if(!shown)
        put(o, "(empty)");
}

static const char* const noise[] = {"[INFO] login ok", "[WARN] disk 91%",
                                    "[INFO] cron ran", "[ERROR] timeout"};

// What cat prints for each kind of file, before any pipe.
static void cat_file(ClWorld* w, ClPlay* p, Out* o, unsigned i, bool root)
{
    ClNode* n = &w->node[i];
    if((n->flags & NF_ROOT) && !root)
    {
        put2(o, "cat: ", n->name);
        put(o, "Permission denied");
        return;
    }
    switch(n->kind)
    {
        case N_TEXT:
        case N_SRC:
            if(n->lead != NONE && n->lead < 8)
                w->stale_known |= (uint8_t)(1u << n->lead);
            if(n->pay != NONE)
                reveal(w, p, o, n->pay);
            else
                for(unsigned k = 0; k < n->n; k++)
                    put(o, n->line[k]);
            return;
        case N_KIT:
            if(has(p, n->arg))
            {
                put(o, "Already unpacked.");
                return;
            }
            put(o, "Unpacking...");
            p->unlocks |= 1u << n->arg;
            p->new_unlock = n->arg;
            return;
        case N_LOG:
            put(o, noise[0]);
            put(o, noise[1]);
            put(o, noise[2]);
            put(o, "...240 more lines");
            put(o, "Too long. grep it.");
            return;
        case N_B64:
        {
            if(n->pay == NONE)
                return;
            const ClPay* y = &w->pay[n->pay];
            for(unsigned k = 0; k < y->n; k++)
            {
                char enc[48];
                cl_b64(y->line[k], enc, sizeof enc);
                put(o, enc);
            }
            return;
        }
        case N_ENC:
            put(o, "x9#Lq!0vZ@r%7&kP");
            put(o, "Ue$2*Mh^w8~cB!");
            put(o, "(scrambled)");
            return;
        case N_ZIP:
            put(o, "PK..binary archive");
            put(o, "Try unzip.");
            return;
        case N_DIR:
            put2(o, "cat: is a folder: ", n->name);
            return;
        default:
            put(o, "^?ELF@@#x!%~^..");
            put(o, "Unreadable binary");
            return;
    }
}

static unsigned grep_lines(ClLine* in, unsigned n, const char* word, ClLine* out)
{
    unsigned m = 0;
    for(unsigned i = 0; i < n; i++)
        if(strstr(in[i], word))
            cl_copy(out[m++], sizeof out[0], in[i]);
    return m;
}

static void grep_file(ClWorld* w, ClPlay* p, Out* o, unsigned i, unsigned word)
{
    ClNode* n       = &w->node[i];
    const char* key = w->res[word].label;
    if(n->kind == N_LOG)
    {
        if(n->arg == word)
        {
            reveal(w, p, o, n->pay);
            return;
        }
        for(unsigned k = 0; k < 4; k++)
            if(strstr(noise[k], key) ||
               (!strcmp(key, "error") && k == 3))
                put(o, noise[k]);
        if(o->n == 0)
            put(o, "(no match)");
        return;
    }
    if(n->kind == N_TEXT && !(n->flags & NF_ROOT) && n->pay == NONE)
    {
        ClLine found[4];
        unsigned m = grep_lines(n->line, n->n, key, found);
        for(unsigned k = 0; k < m; k++)
            put(o, found[k]);
        if(!m)
            put(o, "(no match)");
        return;
    }
    if(n->kind == N_TEXT && n->pay != NONE && !(n->flags & NF_ROOT))
    {
        const ClPay* y = &w->pay[n->pay];
        unsigned m     = 0;
        for(unsigned k = 0; k < y->n; k++)
            if(strstr(y->line[k], key))
            {
                put(o, y->line[k]);
                m++;
            }
        if(!m)
            put(o, "(no match)");
        return;
    }
    put(o, n->kind == N_DIR ? "grep: is a folder" : "(no match)");
}

static void strings_file(ClWorld* w,
                         ClPlay* p,
                         Out* o,
                         unsigned i,
                         unsigned word)
{
    ClNode* n = &w->node[i];
    if(n->kind == N_BIN || n->kind == N_EXE)
    {
        if(n->flags & NF_HUGE)
        {
            if(word != NONE && word == n->arg)
            {
                reveal(w, p, o, n->pay);
                return;
            }
            if(word != NONE)
            {
                put(o, "(no match)");
                return;
            }
            put(o, "GCC: (GNU) 12.2");
            put(o, ".text .data .bss");
            put(o, "...812 more lines");
            put(o, "Too long. Pipe it");
            put(o, "into grep.");
            return;
        }
        if(word != NONE)
        {
            put(o, "(no match)");
            return;
        }
        put(o, "libc.so.6");
        put(o, "__stack_chk");
        reveal(w, p, o, n->pay);
        return;
    }
    if(n->kind == N_IMG)
    {
        put(o, "JFIF");
        put(o, "Exif MM");
        return;
    }
    if(n->kind == N_TEXT || n->kind == N_SRC)
    {
        cat_file(w, p, o, i, false);
        return;
    }
    put(o, "(Nothing readable)");
}

// A step's payload that a tool shows for one file, like file or xxd -r.
static unsigned res_for(const ClWorld* w, unsigned kind, unsigned node)
{
    for(unsigned r = 0; r < w->nres; r++)
        if(w->res[r].kind == kind && w->res[r].node == node)
            return r;
    return NONE;
}

// What the file command says each kind of node really is.
static const char* real_type(const ClNode* n)
{
    switch(n->kind)
    {
        case N_DIR:
            return "directory";
        case N_IMG:
            return "JPEG image data";
        case N_ZIP:
            return "Zip archive data";
        case N_BIN:
        case N_EXE:
            return "ELF 64-bit LSB";
        case N_SRC:
            return "C source, ASCII";
        case N_ENC:
        case N_BADPNG:
            return "data";
        case N_PCAP:
            return "pcap capture file";
        case N_DISK:
            return "Linux ext4 image";
        case N_KIT:
            return "CyberLab kit";
        default:
            return "ASCII text";
    }
}

static void move_here(ClWorld* w, ClPlay* p, unsigned node)
{
    ClNode* n = &w->node[node];
    n->box    = p->box;
    n->parent = p->cwd[p->box];
    n->flags  = (uint8_t)((n->flags & ~NF_REMOTE) | NF_SEEN);
}

unsigned cl_run(ClWorld* w,
                ClPlay* p,
                const uint8_t* sel,
                ClLine* out,
                unsigned max)
{
    Out o        = {out, 0, max};
    unsigned cmd = cmd_of(w, p, sel);
    unsigned a   = id_at(w, p, sel, 1);
    unsigned cwd = p->cwd[p->box];
    p->commands++;
    if(p->since_progress < 250)
        p->since_progress++;
    p->progressed = false;
    p->new_unlock = NONE;
    unsigned slots = cl_slots(w, p, sel);
    // Any empty slot means there was nothing to pick.
    for(unsigned s = 1; s < slots; s++)
    {
        unsigned id = id_at(w, p, sel, s);
        bool optional = (cmd == C_LS && s == 1) ||
                        (pipeable(cmd) && s == (cmd == C_ECHO ? 2u : 2u));
        if(id == NONE && !optional)
        {
            put2(&o, labels[cmd < CMDS ? cmd : 0], ": nothing to pick.");
            put(&o, cmd == C_CD || cmd == C_CAT ? "Try ls first." : "Hold A for help.");
            return o.n;
        }
    }
    unsigned pipe = pipeable(cmd) && slots >= 3 ? id_at(w, p, sel, 2) : P_NONE;
    unsigned word = slots >= 4 ? id_at(w, p, sel, 3) : NONE;
    if(pipe == NONE)
        pipe = P_NONE;
    switch(cmd)
    {
        case C_LS:
            listing(w, p, &o, a == NONE ? LS_PLAIN : a);
            break;
        case C_CD:
            if(a == DIR_UP)
                p->cwd[p->box] = w->node[cwd].parent;
            else if(a == DIR_HOME)
                p->cwd[p->box] = w->box[p->box].home;
            else if(a == DIR_ROOT)
                p->cwd[p->box] = w->box[p->box].root;
            else if(a >= DIR_PATH && a < DIR_PATH + MAX_PAYS)
                p->cwd[p->box] = w->pay[a - DIR_PATH].dir;
            else
                p->cwd[p->box] = (uint8_t)a;
            break;
        case C_PWD:
        {
            char path[48];
            cl_path(w, cwd, path, sizeof path);
            put(&o, path);
            break;
        }
        case C_CAT:
            if(pipe == P_NONE)
                cat_file(w, p, &o, a, false);
            else if(pipe == P_GREP)
            {
                if(word == NONE)
                    put(&o, "grep: no word");
                else if(w->node[a].kind == N_LOG || w->node[a].kind == N_TEXT)
                    grep_file(w, p, &o, a, word);
                else
                    put(&o, "Binary file matches");
            }
            else
            {
                if(w->node[a].kind == N_B64)
                    reveal(w, p, &o, w->node[a].pay);
                else
                    put(&o, "base64: invalid input");
            }
            break;
        case C_SSH:
            if(a >= STALE_LOGIN && a < STALE_LOGIN + 2)
            {
                // A false lead: the login was changed.
                put(&o, "Permission denied,");
                put(&o, "please try again.");
                put(&o, "That login is dead.");
                break;
            }
            if(p->depth < MAX_BOXES)
                p->stack[p->depth++] = p->box;
            p->box         = (uint8_t)a;
            p->cwd[a]      = w->box[a].home;
            p->visited    |= (uint8_t)(1u << a);
            put2(&o, "Connected to ", w->box[a].host);
            put2(&o, "Welcome, ", w->box[a].user);
            break;
        case C_EXIT:
            if(p->depth)
            {
                p->box = p->stack[--p->depth];
                put(&o, "Connection closed.");
                put2(&o, "Back on ", w->box[p->box].host);
            }
            break;
        case C_GREP:
            grep_file(w, p, &o, id_at(w, p, sel, 2), a);
            break;
        case C_STRINGS:
            if(pipe == P_GREP)
            {
                if(word == NONE)
                    put(&o, "grep: no word");
                else
                    strings_file(w, p, &o, a, word);
            }
            else
                strings_file(w, p, &o, a, NONE);
            break;
        case C_EXIF:
        {
            ClNode* n = &w->node[a];
            if(n->kind != N_IMG)
            {
                put(&o, "exiftool: no");
                put(&o, "metadata found");
                break;
            }
            put(&o, "File Type: JPEG");
            put(&o, "Camera: CAM-07");
            put(&o, "Comment:");
            reveal(w, p, &o, n->pay);
            break;
        }
        case C_UNZIP:
        {
            if(w->node[a].kind != N_ZIP)
            {
                put(&o, "unzip: not a zip");
                break;
            }
            unsigned got = 0;
            for(unsigned i = 0; i < w->nnodes; i++)
                if((w->node[i].flags & NF_PACKED) && w->node[i].arg == a)
                {
                    w->node[i].flags =
                        (uint8_t)((w->node[i].flags & ~NF_PACKED) | NF_SEEN);
                    put2(&o, "inflating: ", w->node[i].name);
                    got++;
                }
            if(!got)
                put(&o, "Nothing new inside");
            break;
        }
        case C_ECHO:
        {
            if(a == ECHO_USER)
            {
                put(&o, w->box[p->box].user);
                break;
            }
            if(a == ECHO_HOME)
            {
                char path[48];
                cl_path(w, w->box[p->box].home, path, sizeof path);
                put(&o, path);
                break;
            }
            const ClRes* r = &w->res[a];
            if(!r->enc)
                reveal(w, p, &o, r->pay);
            else if(pipe == P_B64)
                reveal(w, p, &o, r->pay);
            else
            {
                char enc[48];
                const ClPay* y   = &w->pay[r->pay];
                const char* what = y->line[0];
                for(unsigned k = 0; k < y->n; k++)
                    if(y->line[k][0] == '/' || !strncmp(y->line[k], "http", 4))
                    {
                        what = y->line[k];
                        break;
                    }
                cl_b64(what, enc, sizeof enc);
                put(&o, enc);
                put(&o, "(base64)");
            }
            break;
        }
        case C_BASE64:
            if(w->node[a].kind == N_B64)
                reveal(w, p, &o, w->node[a].pay);
            else
                put(&o, "base64: invalid input");
            break;
        case C_GIT:
        {
            if(!w->repo.active || cwd != w->repo.dir || p->box != w->node[cwd].box)
            {
                put(&o, "fatal: not a git");
                put(&o, "repository");
                break;
            }
            ClRepo* r = &w->repo;
            switch(a)
            {
                case GIT_STATUS:
                    put2(&o, "On branch ", r->on_dev ? "dev" : "main");
                    put(&o, "nothing to commit");
                    break;
                case GIT_LOG:
                    if(r->on_dev)
                        put(&o, "e9d2 add notes");
                    for(unsigned i = 0; i < 3; i++)
                        if(r->log[i][0])
                            put(&o, r->log[i]);
                    break;
                case GIT_SHOW:
                    if(r->pay != NONE)
                    {
                        put(&o, "commit a1f3e2");
                        put(&o, "Deleted lines:");
                        reveal(w, p, &o, r->pay);
                    }
                    else if(r->on_dev)
                    {
                        put(&o, "commit e9d2");
                        put(&o, "new file: notes.txt");
                    }
                    else
                    {
                        put(&o, "commit c41a");
                        put(&o, "-teh +the");
                    }
                    break;
                case GIT_DIFF:
                    put(&o, "(no changes)");
                    break;
                case GIT_BRANCH:
                    put(&o, r->on_dev ? "  main" : "* main");
                    if(r->dev)
                    {
                        put(&o, r->on_dev ? "* dev" : "  dev");
                        r->branch_known = true;
                    }
                    break;
                case GIT_CHECKOUT:
                {
                    unsigned b = id_at(w, p, sel, 2);
                    r->on_dev  = b == BR_DEV;
                    put2(&o, "Switched to ", r->on_dev ? "dev" : "main");
                    break;
                }
            }
            break;
        }
        case C_CURL:
            put(&o, "HTTP/1.1 200 OK");
            put(&o, "Server: nginx");
            put(&o, "X-Note:");
            reveal(w, p, &o, w->res[a].pay);
            break;
        case C_NC:
            put(&o, "Connected.");
            reveal(w, p, &o, w->res[a].pay);
            put(&o, "Closed.");
            break;
        case C_NMAP:
            put2(&o, "Scanning ", w->res[a].label);
            put(&o, "PORT      SERVICE");
            reveal(w, p, &o, w->res[a].pay);
            break;
        case C_SPLOIT:
            put(&o, "Known holes:");
            reveal(w, p, &o, w->res[a].pay);
            break;
        case C_SUDO:
            if(a == SUDO_L)
            {
                put(&o, "You may run:");
                put(&o, "(root) /bin/cat");
                p->sudo_known = true;
            }
            else
                cat_file(w, p, &o, id_at(w, p, sel, 2), true);
            break;
        case C_GCC:
        {
            ClNode* n = &w->node[a];
            if(n->arg == NONE)
            {
                put(&o, "gcc: errors");
                break;
            }
            move_here(w, p, n->arg);
            put2(&o, "Built ./", w->node[n->arg].name);
            break;
        }
        case C_RUN:
        {
            unsigned f = id_at(w, p, sel, 2);
            if(w->node[f].kind != N_ENC)
            {
                put(&o, "decoder: not an");
                put(&o, ".enc file");
                break;
            }
            put(&o, "Decoding...");
            reveal(w, p, &o, w->node[f].pay);
            break;
        }
        case C_WGET:
        {
            unsigned node = w->res[a].node;
            if(node == NONE)
                break;
            move_here(w, p, node);
            put(&o, "200 OK");
            put2(&o, "Saved: ", w->node[node].name);
            break;
        }
        case C_FILE:
        {
            const ClNode* n = &w->node[a];
            char line[40];
            cl_copy(line, sizeof line, n->name);
            cl_cat(line, sizeof line, ":");
            put(&o, line);
            put2(&o, "  ", real_type(n));
            unsigned r = res_for(w, R_TYPE, a);
            if(r != NONE)
                reveal(w, p, &o, w->res[r].pay);
            break;
        }
        case C_XXD:
        {
            unsigned f      = id_at(w, p, sel, 2);
            ClNode* n       = &w->node[f];
            if(a == MODE_VIEW)
            {
                static const char* const dumps[] = {
                    "ffd8 ffe0 0010 4a46", "504b 0304 1400 0000", "7f45 4c46 0201 0100",
                    "0000 0000 0d0a 1a0a", "d4c3 b2a1 0200 0400", "0000 0000 0000 0000",
                    "4865 6c6c 6f2c 2074"};
                unsigned d = n->kind == N_IMG      ? 0
                             : n->kind == N_ZIP    ? 1
                             : n->kind == N_BIN || n->kind == N_EXE ? 2
                             : n->kind == N_BADPNG ? 3
                             : n->kind == N_PCAP   ? 4
                             : n->kind == N_DISK || n->kind == N_ENC ? 5
                                                   : 6;
                put(&o, "00000000:");
                put(&o, dumps[d]);
                if(n->kind == N_BADPNG)
                {
                    put(&o, "First bytes wiped.");
                    put(&o, "PNG starts 8950 4e47");
                }
                break;
            }
            if(n->kind != N_BADPNG)
            {
                put(&o, "xxd: nothing to fix");
                break;
            }
            n->kind = N_IMG;
            put(&o, "Wrote 8950 4e47 0d0a");
            put(&o, "Header fixed.");
            unsigned r = res_for(w, R_PATCH, f);
            if(r != NONE)
                reveal(w, p, &o, w->res[r].pay);
            break;
        }
        case C_BINWALK:
        {
            unsigned f = id_at(w, p, sel, 2);
            unsigned got = 0;
            put(&o, "OFFSET DESCRIPTION");
            put2(&o, "0      ", real_type(&w->node[f]));
            for(unsigned i = 0; i < w->nnodes; i++)
                if((w->node[i].flags & NF_PACKED) && w->node[i].arg == f)
                {
                    put(&o, "14879  Zip archive");
                    if(a == MODE_FIX)
                    {
                        w->node[i].flags =
                            (uint8_t)((w->node[i].flags & ~NF_PACKED) | NF_SEEN);
                        put2(&o, "Extracted: ", w->node[i].name);
                    }
                    got++;
                }
            if(!got)
                put(&o, "Nothing hidden.");
            break;
        }
        case C_TSHARK:
        {
            const ClNode* n = &w->node[a];
            unsigned f      = id_at(w, p, sel, 2);
            if(n->kind != N_PCAP)
            {
                put(&o, "tshark: not a");
                put(&o, "capture file");
                break;
            }
            static const char* const noise_by[4][2] = {
                {"Q wiki.local A", "Q time.local A"},
                {"GET /index.html 200", "GET /logo.png 200"},
                {"(no ftp traffic)", ""},
                {"(no smb traffic)", ""}};
            if(f == n->arg)
            {
                reveal(w, p, &o, n->pay);
                break;
            }
            for(unsigned k = 0; k < 2 && f < 4; k++)
                if(noise_by[f][k][0])
                    put(&o, noise_by[f][k]);
            break;
        }
        case C_FLS:
        {
            const ClNode* n = &w->node[a];
            if(n->kind != N_DISK)
            {
                put(&o, "fls: not a disk image");
                break;
            }
            put(&o, "r/r 3: notes.txt");
            reveal(w, p, &o, n->pay);
            break;
        }
        case C_ICAT:
        {
            const ClNode* n = &w->node[a];
            unsigned f      = id_at(w, p, sel, 2);
            if(n->kind != N_DISK)
            {
                put(&o, "icat: not a disk image");
                break;
            }
            if(f == INODE_DUD)
            {
                put(&o, "Milk, eggs, bread.");
                break;
            }
            reveal(w, p, &o, w->res[f].pay);
            break;
        }
        default:
            put(&o, "command not found");
            break;
    }
    return o.n;
}

unsigned cl_cmd_id(const ClWorld* w, const ClPlay* p, const uint8_t* sel)
{
    return cmd_of(w, p, sel);
}

unsigned cl_cmd_index(const ClWorld* w, const ClPlay* p, unsigned cmd)
{
    Opts o;
    commands(w, p, &o);
    for(unsigned i = 0; i < o.n; i++)
        if(o.id[i] == cmd)
            return i;
    return NONE;
}
