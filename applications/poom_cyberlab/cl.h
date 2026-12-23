// SPDX-License-Identifier: MIT
// CyberLab terminal edition: a fictional, offline Red Team training sim.
// Pure C11: no device headers, so the whole game runs in host tests.
// Every box, network and service here is a data structure.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum
{
    CL_W    = 128,
    CL_H    = 64,
    CL_FB   = CL_W * CL_H / 8, // page layout, same as the POOM display
    CL_COLS = 21,
    CL_ROWS = 8
};
typedef char ClLine[22];

typedef enum
{
    CK_UP,
    CK_DOWN,
    CK_A,
    CK_B,
    CK_HOLD_A,
    CK_LEFT,
    CK_RIGHT,
    CK_SCROLL_UP, // Up/Down while B is held: scroll the terminal
    CK_SCROLL_DOWN
} ClKey;

typedef enum
{
    LV_NOOB,
    LV_BEGIN,
    LV_INTER,
    LV_ADV,
    LV_FSOC, // F Society: adds nmap and searchsploit
    LEVELS
} ClLevel;

// Things a kit can unlock. Commands from easier levels are ready at the
// start of a case. Each level's own commands come from kits found in play.
typedef enum
{
    U_LS,
    U_CD,
    U_CAT,
    U_PWD,
    U_SSH,
    U_LSA,
    U_GREP,
    U_STRINGS,
    U_EXIF,
    U_UNZIP,
    U_ECHO,
    U_LSLA,
    U_PIPE,
    U_BASE64,
    U_GIT,
    U_CURL,
    U_NC,
    U_SUDO,
    U_GCC,
    U_WGET,
    U_NMAP,
    U_SPLOIT,
    U_FILE,    // Forensics from here on
    U_XXD,
    U_BINWALK,
    U_TSHARK,
    U_TSK,     // fls and icat
    UNLOCKS
} ClUnlock;

// Case categories. Each has its own generator and tools.
typedef enum
{
    CAT_GENERAL,
    CAT_FORENSICS,
    CAT_BUILT
} ClCategory;

typedef enum
{
    C_LS,
    C_CD,
    C_CAT,
    C_PWD,
    C_SSH,
    C_EXIT,
    C_GREP,
    C_STRINGS,
    C_EXIF,
    C_UNZIP,
    C_ECHO,
    C_BASE64,
    C_GIT,
    C_CURL,
    C_NC,
    C_SUDO,
    C_GCC,
    C_RUN,
    C_WGET,
    C_NMAP,
    C_SPLOIT,
    C_FILE,
    C_XXD,
    C_BINWALK,
    C_TSHARK,
    C_FLS,
    C_ICAT,
    CMDS
} ClCmd;

typedef enum
{
    N_DIR,
    N_TEXT,
    N_KIT,
    N_LOG,
    N_BIN,
    N_IMG,
    N_ZIP,
    N_B64,
    N_SRC,
    N_EXE,
    N_ENC,
    N_BADPNG, // a picture with its header wiped
    N_PCAP,   // a traffic capture
    N_DISK    // a disk image
} ClKind;

enum
{
    NF_HIDDEN = 1,   // dotfile, needs ls -a
    NF_PACKED = 2,   // inside a zip until unzip runs
    NF_SEEN   = 4,   // shown by ls, so it can be picked
    NF_ROOT   = 8,   // root only, needs sudo cat
    NF_REPO   = 16,  // directory holds a git repository
    NF_DEV    = 32,  // exists only on the dev branch
    NF_HUGE   = 64,  // strings output needs | grep
    NF_REMOTE = 128  // fetched by wget, not on disk yet
};

enum
{
    NONE        = 0xFF,
    MAX_BOXES   = 4,
    MAX_NODES   = 96,
    MAX_PAYS    = 20,
    MAX_RES     = 16,
    MAX_STEPS   = 12,
    PAY_LINES   = 6,
    MAX_SLOTS   = 5,
    HIST        = 64,
    OUT_LINES   = 24,
    MAX_OPTIONS = 24
};

typedef enum
{
    S_NOTE,
    S_LOGIN,
    S_HIDDEN,
    S_LOG,
    S_BIN,
    S_IMG,
    S_ZIP,
    S_VAR,
    S_NEWEST,
    S_HUGE,
    S_B64,
    S_GIT,
    S_CURL,
    S_NC,
    S_SUDO,
    S_WGET,
    S_SCAN,    // nmap a box you've been pointed at
    S_EXPLOIT, // searchsploit the service the scan found: a way in
    S_FTYPE,   // Forensics: file shows what a file really is
    S_HEADER,  // xxd -r puts back a wiped picture header
    S_CARVE,   // binwalk -e pulls a file out of another
    S_PCAP,    // tshark with the right filter
    S_FLS,     // fls finds a deleted file in a disk image
    S_ICAT,    // icat gets the deleted file back
    STEP_KINDS
} ClStepKind;

typedef enum
{
    T_PLAIN,
    T_IMG,
    T_BIN,
    T_ZIP,
    T_B64,
    T_GIT,
    T_ENC,
    T_ROOT,
    T_HIDE // a dotfile, needs ls -a
} ClTarget;

// How a case's route is laid out.
typedef enum
{
    SH_SPREAD, // hops anywhere along the way
    SH_EARLY,  // hop out fast, then dig on the far box
    SH_LATE,   // dig on the foothold, then hop
    SH_BACK,   // the target waits back on the first box
    SHAPES
} ClShape;

// A payload is what a step hides: text plus the facts it teaches.
typedef enum
{
    G_NONE,
    G_LOGIN, // arg = box
    G_RES,   // arg = resource
    G_SUDO,
    G_BRANCH
} ClGrant;

typedef struct
{
    uint8_t n, step;
    uint8_t dir, box; // folder this payload points at, or NONE
    char path[22];    // that folder's path, offered to cd once seen
    bool final;
    uint8_t grant[2][2]; // {kind, arg}
    ClLine line[PAY_LINES];
} ClPay;

typedef struct
{
    char name[14];
    uint8_t box, parent, kind, flags;
    uint8_t arg;  // kit: unlock; log/bin: word resource
    uint8_t day;  // shown by ls -la
    uint8_t pay;  // payload index or NONE
    uint8_t n;    // what cat shows when no payload is attached
    uint8_t lead; // stale login this file tells you about, or NONE
    ClLine line[4];
} ClNode;

typedef struct
{
    char host[9], user[7];
    char login[24]; // "-p 2222 ops@relay"
    uint16_t port;
    uint8_t root, home;
    bool known;
} ClBox;

typedef enum
{
    R_WORD,
    R_VAR,
    R_URL,  // curl -I shows headers
    R_FILE, // wget saves a file
    R_SVC,
    R_HOST,  // nmap scans it
    R_VULN,  // searchsploit looks it up
    R_TYPE,  // file on node shows pay
    R_PATCH, // xxd -r on node shows pay
    R_INODE  // icat can restore it
} ClResKind;

typedef struct
{
    uint8_t kind, pay, node; // node: R_FILE target
    bool known, enc;         // enc: echo prints base64
    char label[22];
} ClRes;

typedef struct
{
    uint8_t dir, pay; // pay revealed by git show (or dev-branch file)
    bool active, dev, on_dev, branch_known;
    ClLine log[3];
} ClRepo;

typedef struct
{
    uint8_t kind;    // gadget type
    uint8_t box, dir; // where its node lives
    uint8_t node, res, pay;
    uint8_t unlock;  // unlock this step needs, or NONE
} ClStep;

// Everything about one case. Built from (level, seed) alone.
typedef struct
{
    uint32_t seed;
    uint8_t category, level, theme;
    uint8_t nboxes, nnodes, npays, nres, nsteps;
    uint8_t target, target_box;
    ClBox box[MAX_BOXES];
    ClNode node[MAX_NODES];
    ClPay pay[MAX_PAYS];
    ClRes res[MAX_RES];
    ClRepo repo;
    ClStep step[MAX_STEPS];
    uint8_t target_unlock, target_kind, kit_of[UNLOCKS];
    uint32_t start_unlocks;
    uint8_t shape;      // ClShape
    bool local_decoder; // T_ENC: decoder.c waits beside the target
    // False leads: old logins that no longer work.
    uint8_t nstale, stale_known; // stale_known: bit per stale login
    char stale[2][24];
} ClWorld;

// What the player has done so far in a case.
typedef struct
{
    uint32_t unlocks;
    uint8_t box, cwd[MAX_BOXES];
    uint8_t stack[MAX_BOXES], depth;
    uint8_t progress;  // payloads seen, in chain order
    uint32_t seen_pay; // bit per payload
    bool sudo_known, won, target_seen, target_told, progressed;
    uint16_t commands;
    uint8_t since_progress, visited;
    uint8_t new_unlock; // set by a kit, NONE otherwise
} ClPlay;

// Engine API (cl_world.c, cl_cmd.c)
void cl_generate(ClWorld* w, unsigned level, uint32_t seed); // General Skills
void cl_generate_in(ClWorld* w, unsigned category, unsigned level, uint32_t seed);
void cl_begin(const ClWorld* w, ClPlay* p);
unsigned cl_slots(const ClWorld* w, const ClPlay* p, const uint8_t* sel);
unsigned cl_options(const ClWorld* w,
                    const ClPlay* p,
                    const uint8_t* sel,
                    unsigned slot,
                    const char** labels,
                    unsigned max);
// Runs the built command. Output lines go to out (each <= 21 chars).
unsigned cl_run(ClWorld* w,
                ClPlay* p,
                const uint8_t* sel,
                ClLine* out,
                unsigned max);
void cl_command_text(const ClWorld* w,
                     const ClPlay* p,
                     const uint8_t* sel,
                     char* buf,
                     unsigned size);
const char* cl_help(unsigned cmd, unsigned line); // 4 lines, NULL past end
const char* cl_unlock_name(unsigned unlock);
const char* cl_unlock_info(unsigned unlock);
const char* cl_level_name(unsigned level);
const char* cl_theme_org(const ClWorld* w);    // the company the case is set in
const char* cl_theme_target(const ClWorld* w); // what the contact wants from it
unsigned cl_brief(const ClWorld* w, ClLine* out, unsigned max);
unsigned cl_hint(const ClWorld* w, ClPlay* p, ClLine* out, unsigned max);
unsigned cl_after_unlock(const ClWorld* w,
                         const ClPlay* p,
                         ClLine* out,
                         unsigned max);
unsigned cl_win_lines(const ClWorld* w, ClLine* out, unsigned max);
enum
{
    CL_PAW_UP = 0xFE // the paw points at ".."
};
unsigned cl_paw(const ClWorld* w, const ClPlay* p);
void cl_path(const ClWorld* w, unsigned node, char* buf, unsigned size);
unsigned cl_wrap(const char* text,
                 const char* first,
                 const char* rest,
                 ClLine* out,
                 unsigned max);
void cl_b64(const char* in, char* out, unsigned size);

// Small helpers shared by the C files
void cl_copy(char* dst, unsigned size, const char* src);
void cl_cat(char* dst, unsigned size, const char* src);
void cl_num(char* dst, unsigned size, unsigned value, unsigned width);
uint32_t cl_rand(uint32_t* state);

// Command id behind slot 0, and the slot-0 index of a command (or NONE).
unsigned cl_cmd_id(const ClWorld* w, const ClPlay* p, const uint8_t* sel);
unsigned cl_cmd_index(const ClWorld* w, const ClPlay* p, unsigned cmd);
