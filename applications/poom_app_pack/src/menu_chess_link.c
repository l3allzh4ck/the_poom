// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/**
 * @file menu_chess_link.c
 * @brief CHESS LINK: two POOMs play chess against each other over ESP-NOW.
 *
 * Every POOM in the app broadcasts a STATE frame four times a second on a fixed
 * channel. The frame carries the whole game (board, side to move, castling, en
 * passant, clocks, result) plus a version number that goes up with every
 * change. A POOM adopts the other POOM's game whenever it carries a higher
 * version, so a lost frame only delays a move until the next frame, and a POOM
 * that left the app or restarted gets the game back from the other one.
 *
 * Only the player to move can add a move, so the two copies never fork on a
 * move. Resigning and agreeing a draw also bump the version; if both sides
 * change the game at the same version, the finished game wins, then the copy
 * of the POOM with the lower MAC.
 *
 * To start, both players pick each other in the lobby and press A. The POOM
 * with the lower MAC creates the game and picks the colours (random for the
 * first game with that POOM, swapped for every rematch).
 *
 * Frames are not encrypted: anyone near can read the moves.
 */

#include "menu_chess_link.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "Arduboy2.h"
#include "button_driver.h"
#include "buzzer.h"
#include "chess_rules.h"
#include "esp_err.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "input_events.h"
#include "poom_espnow.h"
#include "poom_sbus.h"
#include "poom_wifi_ctrl.h"

#define POOM_MENU_RESUME_TOPIC "poom/menu/resume"

#ifndef BUTTON_PRESS_DOWN
#define BUTTON_PRESS_DOWN (0U)
#endif
#ifndef BUTTON_SINGLE_CLICK
#define BUTTON_SINGLE_CLICK (4U)
#endif

#define CL_TASK_STACK (6144U)
#define CL_TASK_PRIO (4U)
#define CL_BUTTON_QUEUE_DEPTH (8U)
#define CL_LOOP_MS (30U)
#define CL_BLINK_MS (350U)
#define CL_STATUS_HOLD_MS (1500U)

#define CL_CHANNEL (6U)
#define CL_STATE_MS (250U)
#define CL_STATE_JITTER_MS (60U)
#define CL_LOST_MS (2500U)
#define CL_VERSION (1U)
#define CL_MAX_PEERS (4U)
#define CL_INBOX (6U)
#define CL_HIST_MAX (104U)
#define CL_NO_VER (0xffffU)

#define CL_PANEL_X (66)

#define CL_FLAG_READY (0x01U)
#define CL_FLAG_GAME (0x02U)

typedef enum
{
    CL_RES_NONE = 0,
    CL_RES_WHITE_MATES,
    CL_RES_BLACK_MATES,
    CL_RES_WHITE_RESIGNED,
    CL_RES_BLACK_RESIGNED,
    CL_RES_STALEMATE,
    CL_RES_DRAW_AGREED,
    CL_RES_DRAW_50,
    CL_RES_DRAW_REPEAT,
    CL_RES_DRAW_MATERIAL,
} cl_result_t;

/* Over-the-air frame. Little-endian, packed, sent whole (65 bytes). */
typedef struct __attribute__((packed))
{
    uint8_t magic[4];        /* "PCHS" */
    uint8_t version;         /* CL_VERSION */
    uint8_t flags;           /* CL_FLAG_* */
    uint8_t dst[6];          /* READY: who I want to play. GAME: my opponent */
    uint32_t game_id;        /* GAME: random id of the game */
    uint8_t color;           /* GAME: the sender's colour */
    uint8_t result;          /* GAME: cl_result_t */
    uint16_t ver;            /* GAME: goes up with every change */
    uint16_t ply;
    uint8_t board[32];       /* two squares per byte, a1 in the low nibble of byte 0 */
    uint8_t side;
    uint8_t castle;
    uint8_t ep;
    uint8_t halfmove;
    uint16_t last_move;      /* CHESS_NO_MOVE when none */
    uint16_t draw_offer_ver; /* the sender offers a draw while ver equals this */
    uint8_t reserved[2];
} cl_pkt_t;

typedef struct
{
    uint8_t src[6];
    int8_t rssi;
    cl_pkt_t pkt;
} cl_inbox_t;

typedef struct
{
    bool used;
    uint8_t mac[6];
    uint32_t last_ms;
    int8_t rssi;
    cl_pkt_t pkt; /* latest frame */
} cl_peer_t;

/* The game lives outside the task so it survives leaving the app. */
typedef struct
{
    bool valid;
    uint32_t id;
    uint8_t opp[6];
    uint8_t my_color;
    uint8_t result;
    uint16_t ver;
    chess_pos_t pos;
    uint16_t last_move;
    uint16_t my_draw_offer_ver;
    uint16_t declined_ver;
    uint8_t hist_n;
    uint32_t hist[CL_HIST_MAX];
} cl_game_t;

typedef enum
{
    CL_UI_LOBBY = 0,
    CL_UI_GAME,
} cl_ui_t;

typedef enum
{
    CL_OV_NONE = 0,
    CL_OV_PROMO,
    CL_OV_MENU,
    CL_OV_RESIGN,
    CL_OV_DRAW,
} cl_overlay_t;

typedef struct
{
    uint8_t button;
    uint8_t event;
    uint32_t ts_ms;
} cl_button_msg_t;

static const uint8_t s_magic[4] = {'P', 'C', 'H', 'S'};
static const uint8_t s_bcast[6] = {0xffU, 0xffU, 0xffU, 0xffU, 0xffU, 0xffU};

/* Piece sprites, 6 wide x 7 tall, bit 5 = left column. Index = piece type. */
static const uint8_t s_sprites[7][7] = {
    {0},
    {0x00, 0x0C, 0x1E, 0x0C, 0x0C, 0x1E, 0x3F}, /* pawn */
    {0x0C, 0x1E, 0x3F, 0x37, 0x07, 0x0F, 0x1F}, /* knight */
    {0x0C, 0x16, 0x1A, 0x1E, 0x0C, 0x1E, 0x3F}, /* bishop */
    {0x2D, 0x3F, 0x1E, 0x1E, 0x1E, 0x1E, 0x3F}, /* rook */
    {0x0C, 0x2D, 0x3F, 0x1E, 0x0C, 0x1E, 0x3F}, /* queen */
    {0x0C, 0x1E, 0x0C, 0x3F, 0x1E, 0x1E, 0x3F}, /* king */
};

static const char *const s_promo_names[4] = {"QUEEN", "ROOK", "BISHOP", "KNIGHT"};
static const uint8_t s_promo_types[4] = {CHESS_QUEEN, CHESS_ROOK, CHESS_BISHOP, CHESS_KNIGHT};
static const char *const s_menu_items[4] = {"RESUME", "OFFER DRAW", "RESIGN", "LEAVE"};

/* RX callback -> app task. */
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_active = false;
static cl_inbox_t s_inbox[CL_INBOX];
static uint8_t s_inbox_head = 0U;
static uint8_t s_inbox_count = 0U;

/* App task only. */
static uint8_t s_my_mac[6];
static cl_game_t s_game;
static cl_peer_t s_peers[CL_MAX_PEERS];
static uint16_t s_legal[CHESS_MAX_MOVES];
static int s_legal_n = 0;

static uint32_t cl_now_ms_(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

static void cl_mac_tag_(const uint8_t mac[6], char out[7])
{
    (void)snprintf(out, 7, "%02X%02X%02X", mac[3], mac[4], mac[5]);
}

static void cl_beep_(uint32_t hz, uint32_t ms)
{
#if defined(PIN_NUM_BUZZER)
    buzzer_tone(hz, ms);
#else
    (void)hz;
    vTaskDelay(pdMS_TO_TICKS(ms));
#endif
}

/* ---- Radio ------------------------------------------------------------ */

static void cl_rx_cb_(const poom_espnow_rx_frame_t *frame, void *user_ctx)
{
    (void)user_ctx;
    if ((frame == NULL) || !s_active || (frame->len < sizeof(cl_pkt_t)))
    {
        return;
    }
    const cl_pkt_t *pkt = (const cl_pkt_t *)frame->data;
    if ((memcmp(pkt->magic, s_magic, sizeof(s_magic)) != 0) || (pkt->version != CL_VERSION))
    {
        return;
    }

    portENTER_CRITICAL(&s_lock);
    const uint8_t slot = (uint8_t)((s_inbox_head + s_inbox_count) % CL_INBOX);
    memcpy(s_inbox[slot].src, frame->src_mac, 6U);
    s_inbox[slot].rssi = frame->rssi_dbm;
    memcpy(&s_inbox[slot].pkt, frame->data, sizeof(cl_pkt_t));
    if (s_inbox_count < CL_INBOX)
    {
        ++s_inbox_count;
    }
    else
    {
        s_inbox_head = (uint8_t)((s_inbox_head + 1U) % CL_INBOX); /* drop the oldest */
    }
    portEXIT_CRITICAL(&s_lock);
}

static bool cl_inbox_pop_(cl_inbox_t *out)
{
    bool got = false;
    portENTER_CRITICAL(&s_lock);
    if (s_inbox_count > 0U)
    {
        *out = s_inbox[s_inbox_head];
        s_inbox_head = (uint8_t)((s_inbox_head + 1U) % CL_INBOX);
        --s_inbox_count;
        got = true;
    }
    portEXIT_CRITICAL(&s_lock);
    return got;
}

static void cl_send_state_(bool ready, const uint8_t ready_dst[6])
{
    cl_pkt_t pkt;
    memset(&pkt, 0, sizeof(pkt));
    memcpy(pkt.magic, s_magic, sizeof(s_magic));
    pkt.version = CL_VERSION;
    pkt.last_move = CHESS_NO_MOVE;
    pkt.draw_offer_ver = CL_NO_VER;
    memcpy(pkt.dst, s_bcast, 6U);
    if (ready)
    {
        pkt.flags |= CL_FLAG_READY;
        memcpy(pkt.dst, ready_dst, 6U);
    }
    if (s_game.valid)
    {
        pkt.flags |= CL_FLAG_GAME;
        if (!ready)
        {
            memcpy(pkt.dst, s_game.opp, 6U);
        }
        pkt.game_id = s_game.id;
        pkt.color = s_game.my_color;
        pkt.result = s_game.result;
        pkt.ver = s_game.ver;
        pkt.ply = s_game.pos.ply;
        for (int i = 0; i < 32; ++i)
        {
            pkt.board[i] = (uint8_t)((s_game.pos.sq[2 * i] & 0x0fU) | ((s_game.pos.sq[2 * i + 1] & 0x0fU) << 4));
        }
        pkt.side = s_game.pos.side;
        pkt.castle = s_game.pos.castle;
        pkt.ep = s_game.pos.ep;
        pkt.halfmove = s_game.pos.halfmove;
        pkt.last_move = s_game.last_move;
        pkt.draw_offer_ver = s_game.my_draw_offer_ver;
    }
    (void)poom_espnow_send(s_bcast, &pkt, sizeof(pkt));
}

/* ---- Game state ------------------------------------------------------- */

static void cl_refresh_legal_(void)
{
    s_legal_n = chess_gen_legal(&s_game.pos, s_legal);
}

static void cl_hist_reset_(void)
{
    s_game.hist[0] = chess_pos_hash(&s_game.pos);
    s_game.hist_n = 1U;
}

static void cl_hist_push_(void)
{
    if ((s_game.pos.halfmove == 0U) || (s_game.hist_n >= CL_HIST_MAX))
    {
        cl_hist_reset_();
        return;
    }
    s_game.hist[s_game.hist_n++] = chess_pos_hash(&s_game.pos);
}

/* Result of the position just reached, judged for the side that just moved. */
static uint8_t cl_judge_(void)
{
    if (s_legal_n == 0)
    {
        if (chess_in_check(&s_game.pos, s_game.pos.side))
        {
            return (s_game.pos.side == CHESS_WHITE) ? CL_RES_BLACK_MATES : CL_RES_WHITE_MATES;
        }
        return CL_RES_STALEMATE;
    }
    if (chess_insufficient(&s_game.pos))
    {
        return CL_RES_DRAW_MATERIAL;
    }
    if (s_game.pos.halfmove >= 100U)
    {
        return CL_RES_DRAW_50;
    }
    const uint32_t h = s_game.hist[s_game.hist_n - 1U];
    uint8_t seen = 0U;
    for (uint8_t i = 0U; i < s_game.hist_n; ++i)
    {
        if (s_game.hist[i] == h)
        {
            ++seen;
        }
    }
    return (seen >= 3U) ? CL_RES_DRAW_REPEAT : CL_RES_NONE;
}

static void cl_new_game_(const uint8_t opp[6], uint32_t id, uint8_t my_color)
{
    memset(&s_game, 0, sizeof(s_game));
    s_game.valid = true;
    s_game.id = id;
    memcpy(s_game.opp, opp, 6U);
    s_game.my_color = my_color;
    s_game.ver = 1U;
    chess_pos_start(&s_game.pos);
    s_game.last_move = CHESS_NO_MOVE;
    s_game.my_draw_offer_ver = CL_NO_VER;
    s_game.declined_ver = CL_NO_VER;
    cl_hist_reset_();
    cl_refresh_legal_();
}

static void cl_unpack_pos_(const cl_pkt_t *pkt, chess_pos_t *pos)
{
    memset(pos, 0, sizeof(*pos));
    for (int i = 0; i < 32; ++i)
    {
        pos->sq[2 * i] = (uint8_t)(pkt->board[i] & 0x0fU);
        pos->sq[2 * i + 1] = (uint8_t)(pkt->board[i] >> 4);
    }
    pos->side = (uint8_t)(pkt->side & 1U);
    pos->castle = (uint8_t)(pkt->castle & 0x0fU);
    pos->ep = (pkt->ep < 64U) ? pkt->ep : CHESS_NO_SQ;
    pos->halfmove = pkt->halfmove;
    pos->ply = pkt->ply;
}

/* Takes the other POOM's copy of the game. Returns true when the board changed. */
static bool cl_adopt_(const cl_pkt_t *pkt)
{
    chess_pos_t theirs;
    cl_unpack_pos_(pkt, &theirs);
    const bool board_changed = (memcmp(theirs.sq, s_game.pos.sq, 64U) != 0) || (theirs.ply != s_game.pos.ply);

    bool keep_hist = false;
    if ((theirs.ply == (uint16_t)(s_game.pos.ply + 1U)) && (pkt->last_move != CHESS_NO_MOVE))
    {
        /* One move ahead: check it is a legal move from our copy. */
        for (int i = 0; i < s_legal_n; ++i)
        {
            if (s_legal[i] == pkt->last_move)
            {
                chess_pos_t next = s_game.pos;
                chess_make_move(&next, pkt->last_move);
                keep_hist = (memcmp(next.sq, theirs.sq, 64U) == 0);
                break;
            }
        }
    }
    else if (!board_changed)
    {
        keep_hist = true;
    }

    s_game.pos = theirs;
    s_game.result = (pkt->result <= CL_RES_DRAW_MATERIAL) ? pkt->result : CL_RES_DRAW_AGREED;
    s_game.ver = pkt->ver;
    s_game.last_move = pkt->last_move;
    if (keep_hist && board_changed)
    {
        cl_hist_push_();
    }
    else if (!keep_hist)
    {
        cl_hist_reset_();
    }
    cl_refresh_legal_();
    return board_changed;
}

static void cl_play_move_(uint16_t m)
{
    chess_make_move(&s_game.pos, m);
    s_game.last_move = m;
    cl_hist_push_();
    cl_refresh_legal_();
    ++s_game.ver;
    s_game.result = cl_judge_();
}

static bool cl_my_turn_(void)
{
    return s_game.valid && (s_game.result == CL_RES_NONE) && (s_game.pos.side == s_game.my_color);
}

static bool cl_i_won_(void)
{
    const uint8_t r = s_game.result;
    if ((r == CL_RES_WHITE_MATES) || (r == CL_RES_BLACK_RESIGNED))
    {
        return s_game.my_color == CHESS_WHITE;
    }
    if ((r == CL_RES_BLACK_MATES) || (r == CL_RES_WHITE_RESIGNED))
    {
        return s_game.my_color == CHESS_BLACK;
    }
    return false;
}

static bool cl_is_draw_(void)
{
    return s_game.result >= CL_RES_STALEMATE;
}

/* ---- Peers ------------------------------------------------------------ */

static cl_peer_t *cl_peer_find_(const uint8_t mac[6])
{
    for (uint8_t i = 0U; i < CL_MAX_PEERS; ++i)
    {
        if (s_peers[i].used && (memcmp(s_peers[i].mac, mac, 6U) == 0))
        {
            return &s_peers[i];
        }
    }
    return NULL;
}

static cl_peer_t *cl_peer_note_(const uint8_t mac[6], int8_t rssi, const cl_pkt_t *pkt, uint32_t now)
{
    cl_peer_t *p = cl_peer_find_(mac);
    if (p == NULL)
    {
        int slot = -1;
        for (uint8_t i = 0U; i < CL_MAX_PEERS; ++i)
        {
            if (!s_peers[i].used)
            {
                slot = (int)i;
                break;
            }
            if ((slot < 0) || (s_peers[i].last_ms < s_peers[slot].last_ms))
            {
                slot = (int)i;
            }
        }
        p = &s_peers[slot];
        memset(p, 0, sizeof(*p));
        p->used = true;
        memcpy(p->mac, mac, 6U);
    }
    p->last_ms = now;
    if (rssi != 0)
    {
        p->rssi = rssi;
    }
    p->pkt = *pkt;
    return p;
}

static bool cl_peer_alive_(const cl_peer_t *p, uint32_t now)
{
    return (p != NULL) && p->used && ((now - p->last_ms) < CL_LOST_MS);
}

/* ---- Drawing ---------------------------------------------------------- */

static void cl_text_(int16_t x, int16_t y, const char *text)
{
    poom_arduboy_set_cursor(x, y);
    (void)poom_arduboy_print(text);
}

static uint8_t cl_screen_to_sq_(uint8_t cx, uint8_t cy)
{
    if (s_game.my_color == CHESS_BLACK)
    {
        return (uint8_t)(cy * 8U + (7U - cx));
    }
    return (uint8_t)((7U - cy) * 8U + cx);
}

static void cl_draw_piece_(int16_t x, int16_t y, uint8_t piece)
{
    uint8_t body[8] = {0};
    uint8_t halo[8] = {0};
    const uint8_t *spr = s_sprites[CHESS_TYPE(piece)];
    for (int r = 0; r < 7; ++r)
    {
        body[r + 1] = (uint8_t)(spr[r] << 1); /* bit 6 = column 1 of the square, bit 7 = column 0 */
    }
    for (int r = 0; r < 8; ++r)
    {
        uint8_t m = 0U;
        for (int dr = -1; dr <= 1; ++dr)
        {
            const int rr = r + dr;
            if ((rr >= 0) && (rr < 8))
            {
                m |= (uint8_t)(body[rr] | (body[rr] << 1) | (body[rr] >> 1));
            }
        }
        halo[r] = m;
    }
    const uint8_t body_color = (CHESS_COLOR(piece) == CHESS_WHITE) ? WHITE : BLACK;
    const uint8_t halo_color = (CHESS_COLOR(piece) == CHESS_WHITE) ? BLACK : WHITE;
    for (int r = 0; r < 8; ++r)
    {
        for (int c = 0; c < 8; ++c)
        {
            const uint8_t bit = (uint8_t)(0x80U >> c);
            if (body[r] & bit)
            {
                poom_arduboy_draw_pixel((int16_t)(x + c), (int16_t)(y + r), body_color);
            }
            else if (halo[r] & bit)
            {
                poom_arduboy_draw_pixel((int16_t)(x + c), (int16_t)(y + r), halo_color);
            }
        }
    }
}

static void cl_draw_board_(uint8_t cur_x, uint8_t cur_y, bool cursor_on, uint8_t sel_sq)
{
    for (uint8_t cy = 0U; cy < 8U; ++cy)
    {
        for (uint8_t cx = 0U; cx < 8U; ++cx)
        {
            const uint8_t sq = cl_screen_to_sq_(cx, cy);
            const int16_t x = (int16_t)(cx * 8U);
            const int16_t y = (int16_t)(cy * 8U);
            if ((((sq & 7U) + (sq >> 3)) & 1U) == 0U)
            {
                /* Dark square: a light dot pattern. */
                for (int16_t j = 0; j < 8; j += 2)
                {
                    for (int16_t i = 0; i < 8; i += 2)
                    {
                        poom_arduboy_draw_pixel((int16_t)(x + i), (int16_t)(y + j), WHITE);
                    }
                }
            }
            if (s_game.pos.sq[sq] != CHESS_EMPTY)
            {
                cl_draw_piece_(x, y, s_game.pos.sq[sq]);
            }
            if (sel_sq != CHESS_NO_SQ)
            {
                for (int i = 0; i < s_legal_n; ++i)
                {
                    if ((CHESS_FROM(s_legal[i]) == sel_sq) && (CHESS_TO(s_legal[i]) == sq))
                    {
                        poom_arduboy_fill_rect((int16_t)(x + 3), (int16_t)(y + 3), 2, 2, INVERT);
                        break;
                    }
                }
            }
        }
    }

    if (sel_sq != CHESS_NO_SQ)
    {
        for (uint8_t cy = 0U; cy < 8U; ++cy)
        {
            for (uint8_t cx = 0U; cx < 8U; ++cx)
            {
                if (cl_screen_to_sq_(cx, cy) == sel_sq)
                {
                    poom_arduboy_draw_rect((int16_t)(cx * 8U), (int16_t)(cy * 8U), 8, 8, INVERT);
                }
            }
        }
    }

    if (cursor_on)
    {
        const int16_t x = (int16_t)(cur_x * 8U);
        const int16_t y = (int16_t)(cur_y * 8U);
        if (cl_screen_to_sq_(cur_x, cur_y) == sel_sq)
        {
            poom_arduboy_draw_rect(x, y, 8, 8, INVERT); /* blink the selection itself */
        }
        else
        {
            /* Four corner brackets. */
            poom_arduboy_draw_fast_hline(x, y, 3, INVERT);
            poom_arduboy_draw_fast_vline(x, (int16_t)(y + 1), 2, INVERT);
            poom_arduboy_draw_fast_hline((int16_t)(x + 5), y, 3, INVERT);
            poom_arduboy_draw_fast_vline((int16_t)(x + 7), (int16_t)(y + 1), 2, INVERT);
            poom_arduboy_draw_fast_hline(x, (int16_t)(y + 7), 3, INVERT);
            poom_arduboy_draw_fast_vline(x, (int16_t)(y + 5), 2, INVERT);
            poom_arduboy_draw_fast_hline((int16_t)(x + 5), (int16_t)(y + 7), 3, INVERT);
            poom_arduboy_draw_fast_vline((int16_t)(x + 7), (int16_t)(y + 5), 2, INVERT);
        }
    }
}

static const char *cl_result_line_(void)
{
    switch (s_game.result)
    {
    case CL_RES_WHITE_MATES:
    case CL_RES_BLACK_MATES:
        return "CHECKMATE";
    case CL_RES_WHITE_RESIGNED:
    case CL_RES_BLACK_RESIGNED:
        return "RESIGNED";
    case CL_RES_STALEMATE:
        return "STALEMATE";
    case CL_RES_DRAW_AGREED:
        return "DRAW AGRD";
    case CL_RES_DRAW_50:
        return "50 MOVES";
    case CL_RES_DRAW_REPEAT:
        return "REPEATED";
    case CL_RES_DRAW_MATERIAL:
        return "NO MATING";
    default:
        return "";
    }
}

typedef struct
{
    cl_overlay_t overlay;
    uint8_t promo_pick;
    uint8_t menu_pick;
    bool ready;
    uint8_t ready_dst[6];
    bool opp_alive;
    int8_t opp_rssi;
    bool opp_offers_draw;
    bool opp_wants_rematch;
} cl_panel_t;

static void cl_draw_panel_(const cl_panel_t *pv, bool blink)
{
    char line[24];
    const int16_t x = CL_PANEL_X;

    cl_text_((int16_t)(x + 1), 1, "CHESSLINK");
    poom_arduboy_fill_rect((int16_t)(x - 1), 0, (int16_t)(ARDUBOY_WIDTH - x + 1), 10, INVERT);

    if (pv->overlay == CL_OV_PROMO)
    {
        cl_text_(x, 14, "PROMOTE:");
        (void)snprintf(line, sizeof(line), "<%s>", s_promo_names[pv->promo_pick]);
        cl_text_(x, 26, line);
        cl_text_(x, 44, "A:OK");
        cl_text_(x, 54, "B:BACK");
        return;
    }
    if (pv->overlay == CL_OV_MENU)
    {
        for (uint8_t i = 0U; i < 4U; ++i)
        {
            const char *label = s_menu_items[i];
            if ((i == 1U) && (s_game.my_draw_offer_ver == s_game.ver))
            {
                label = "DRAW SENT";
            }
            cl_text_(x, (int16_t)(14 + i * 10), label);
            if (i == pv->menu_pick)
            {
                poom_arduboy_fill_rect((int16_t)(x - 1), (int16_t)(13 + i * 10), (int16_t)(ARDUBOY_WIDTH - x + 1), 9,
                                       INVERT);
            }
        }
        cl_text_(x, 55, "A:PICK");
        return;
    }
    if (pv->overlay == CL_OV_RESIGN)
    {
        cl_text_(x, 14, "RESIGN?");
        cl_text_(x, 34, "A:YES");
        cl_text_(x, 44, "B:NO");
        return;
    }
    if (pv->overlay == CL_OV_DRAW)
    {
        cl_text_(x, 14, "THEY OFFER");
        cl_text_(x, 24, "A DRAW");
        cl_text_(x, 40, "A:ACCEPT");
        cl_text_(x, 50, "B:DECLINE");
        return;
    }

    if (s_game.result != CL_RES_NONE)
    {
        cl_text_(x, 13, cl_result_line_());
        if (cl_is_draw_())
        {
            cl_text_(x, 23, "DRAW");
        }
        else
        {
            cl_text_(x, 23, cl_i_won_() ? "YOU WIN!" : "YOU LOSE");
        }
        if (pv->ready)
        {
            cl_text_(x, 35, "WAITING");
            cl_text_(x, 45, "FOR THEM");
        }
        else
        {
            cl_text_(x, 35, pv->opp_wants_rematch ? "REMATCH?" : "");
            cl_text_(x, 45, "A:REMATCH");
        }
        cl_text_(x, 55, "B:EXIT");
        return;
    }

    cl_text_(x, 13, (s_game.my_color == CHESS_WHITE) ? "YOU WHITE" : "YOU BLACK");
    if (cl_my_turn_())
    {
        cl_text_(x, 23, blink ? "YOUR MOVE" : "");
    }
    else
    {
        cl_text_(x, 23, "THEIR MOVE");
    }
    if (chess_in_check(&s_game.pos, s_game.pos.side))
    {
        cl_text_(x, 33, "CHECK!");
    }
    else if (s_game.my_draw_offer_ver == s_game.ver)
    {
        cl_text_(x, 33, "DRAW SENT");
    }
    if (s_game.last_move != CHESS_NO_MOVE)
    {
        char mv[8];
        chess_move_str(NULL, s_game.last_move, mv);
        (void)snprintf(line, sizeof(line), "%u.%s", (unsigned)((s_game.pos.ply + 1U) / 2U), mv);
        cl_text_(x, 43, line);
    }
    if (pv->opp_alive)
    {
        (void)snprintf(line, sizeof(line), "LINK %d", (int)pv->opp_rssi);
    }
    else
    {
        (void)snprintf(line, sizeof(line), blink ? "LINK LOST" : "");
    }
    cl_text_(x, 54, line);
}

static void cl_draw_lobby_(const cl_panel_t *pv, uint8_t pick, uint32_t now)
{
    char line[32];
    char tag[7];

    poom_arduboy_clear();
    poom_arduboy_set_text_size(1);
    cl_text_(2, 1, "CHESS LINK");
    cl_mac_tag_(s_my_mac, tag);
    (void)snprintf(line, sizeof(line), "ME %s", tag);
    cl_text_(74, 1, line);
    poom_arduboy_fill_rect(0, 0, ARDUBOY_WIDTH, 10, INVERT);

    uint8_t shown = 0U;
    for (uint8_t i = 0U; i < CL_MAX_PEERS; ++i)
    {
        const cl_peer_t *p = &s_peers[i];
        if (!cl_peer_alive_(p, now))
        {
            continue;
        }
        cl_mac_tag_(p->mac, tag);
        const bool wants_me = ((p->pkt.flags & CL_FLAG_READY) != 0U) && (memcmp(p->pkt.dst, s_my_mac, 6U) == 0);
        (void)snprintf(line, sizeof(line), "%c%s %4d %s", (shown == pick) ? '>' : ' ', tag, (int)p->rssi,
                       wants_me ? "READY" : "");
        cl_text_(0, (int16_t)(14 + shown * 10), line);
        ++shown;
    }
    if (shown == 0U)
    {
        cl_text_(0, 16, "LOOKING FOR A POOM");
        cl_text_(0, 28, "OPEN CHESS LINK");
        cl_text_(0, 38, "ON THE OTHER ONE");
    }

    if (pv->ready)
    {
        cl_mac_tag_(pv->ready_dst, tag);
        (void)snprintf(line, sizeof(line), "WAIT %s B:STOP", tag);
        cl_text_(0, 55, line);
    }
    else
    {
        cl_text_(0, 55, (shown > 0U) ? "A:PLAY    B:BACK" : "B:BACK");
    }
    poom_arduboy_display();
}

static void cl_draw_game_(const cl_panel_t *pv, uint8_t cx, uint8_t cy, uint8_t sel_sq, bool blink)
{
    poom_arduboy_clear();
    poom_arduboy_set_text_size(1);
    const bool cursor_on = (pv->overlay == CL_OV_NONE) && (s_game.result == CL_RES_NONE) && blink;
    cl_draw_board_(cx, cy, cursor_on, sel_sq);
    poom_arduboy_draw_fast_vline(64, 0, 64, WHITE);
    cl_draw_panel_(pv, blink);
    poom_arduboy_display();
}

static void cl_draw_status_(const char *l1, const char *l2)
{
    poom_arduboy_clear();
    poom_arduboy_set_text_size(1);
    cl_text_(2, 1, "CHESS LINK");
    poom_arduboy_fill_rect(0, 0, ARDUBOY_WIDTH, 10, INVERT);
    cl_text_(4, 22, (l1 != NULL) ? l1 : "");
    cl_text_(4, 34, (l2 != NULL) ? l2 : "");
    poom_arduboy_display();
}

/* ---- App task --------------------------------------------------------- */

static void cl_button_cb_(const poom_sbus_msg_t *msg, void *user_ctx)
{
    cl_button_msg_t button_msg;
    QueueHandle_t q = (QueueHandle_t)user_ctx;

    if ((msg == NULL) || (msg->len < sizeof(button_event_msg_t)) || (q == NULL))
    {
        return;
    }
    (void)memcpy(&button_msg, msg->data, sizeof(button_msg));
    (void)xQueueSend(q, &button_msg, 0);
}

static void cl_finish_(QueueHandle_t q, bool espnow_started)
{
    s_active = false;
    if (espnow_started)
    {
        (void)poom_espnow_stop();
    }
    (void)poom_sbus_unsubscribe_cb("input/button", cl_button_cb_, q);
    if (q != NULL)
    {
        vQueueDelete(q);
    }
    const uint8_t token = 1U;
    (void)poom_sbus_publish(POOM_MENU_RESUME_TOPIC, &token, sizeof(token), 0U);
    vTaskDelete(NULL);
}

/* The n-th live peer in table order, or NULL. */
static cl_peer_t *cl_live_peer_(uint8_t n, uint32_t now)
{
    uint8_t seen = 0U;
    for (uint8_t i = 0U; i < CL_MAX_PEERS; ++i)
    {
        if (cl_peer_alive_(&s_peers[i], now))
        {
            if (seen == n)
            {
                return &s_peers[i];
            }
            ++seen;
        }
    }
    return NULL;
}

static uint8_t cl_live_count_(uint32_t now)
{
    uint8_t n = 0U;
    for (uint8_t i = 0U; i < CL_MAX_PEERS; ++i)
    {
        if (cl_peer_alive_(&s_peers[i], now))
        {
            ++n;
        }
    }
    return n;
}

static void cl_task_(void *arg)
{
    (void)arg;

    QueueHandle_t q = xQueueCreate(CL_BUTTON_QUEUE_DEPTH, sizeof(cl_button_msg_t));
    if (q == NULL)
    {
        cl_draw_status_("NO MEMORY", "Try again");
        vTaskDelay(pdMS_TO_TICKS(CL_STATUS_HOLD_MS));
        cl_finish_(NULL, false);
        return;
    }
    if (!poom_sbus_subscribe_cb("input/button", cl_button_cb_, q))
    {
        cl_draw_status_("NO INPUT", "Try again");
        vTaskDelay(pdMS_TO_TICKS(CL_STATUS_HOLD_MS));
        cl_finish_(q, false);
        return;
    }

    cl_draw_status_("Starting radio...", NULL);
    memset(s_peers, 0, sizeof(s_peers));
    portENTER_CRITICAL(&s_lock);
    s_inbox_head = 0U;
    s_inbox_count = 0U;
    portEXIT_CRITICAL(&s_lock);

#if defined(PIN_NUM_BUZZER)
    buzzer_init(PIN_NUM_BUZZER);
#endif

    (void)poom_wifi_ctrl_deinit();
    poom_espnow_config_t cfg;
    poom_espnow_config_default(&cfg);
    cfg.channel = CL_CHANNEL;
    cfg.add_broadcast_peer = true;
    poom_espnow_register_rx_cb(cl_rx_cb_, NULL);
    esp_err_t err = poom_espnow_start(&cfg);
    if (err == ESP_OK)
    {
        err = esp_wifi_get_mac(WIFI_IF_STA, s_my_mac);
    }
    if (err != ESP_OK)
    {
        cl_draw_status_("ESP-NOW FAILED", esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(CL_STATUS_HOLD_MS * 2U));
        if (poom_espnow_is_running())
        {
            cl_finish_(q, true);
        }
        else
        {
            (void)poom_wifi_ctrl_deinit();
            cl_finish_(q, false);
        }
        return;
    }
    s_active = true;

    if (s_game.valid)
    {
        cl_refresh_legal_();
    }

    cl_panel_t pv;
    memset(&pv, 0, sizeof(pv));
    cl_ui_t ui = (s_game.valid && (s_game.result == CL_RES_NONE)) ? CL_UI_GAME : CL_UI_LOBBY;
    uint8_t lobby_pick = 0U;
    uint8_t cx = 4U;
    uint8_t cy = 6U;
    uint8_t sel_sq = CHESS_NO_SQ;
    uint16_t promo_move = CHESS_NO_MOVE;
    bool was_alive = false;
    bool quit = false;
    bool send_now = true;
    bool redraw = true;
    uint32_t now = cl_now_ms_();
    uint32_t next_state = now;
    uint32_t next_blink = now;
    bool blink = true;

    (void)xQueueReset(q);

    while (!quit)
    {
        /* ---- Buttons ---- */
        cl_button_msg_t b;
        if (xQueueReceive(q, &b, pdMS_TO_TICKS(CL_LOOP_MS)) == pdPASS)
        {
            const bool arrow = (b.button == BUTTON_LEFT) || (b.button == BUTTON_RIGHT) || (b.button == BUTTON_UP) ||
                               (b.button == BUTTON_DOWN);
            const bool act = arrow ? (b.event == BUTTON_PRESS_DOWN) : (b.event == BUTTON_SINGLE_CLICK);
            now = cl_now_ms_();
            if (act)
            {
                redraw = true;
                blink = true;
                next_blink = now + CL_BLINK_MS;
            }
            if (act && (ui == CL_UI_LOBBY))
            {
                const uint8_t live = cl_live_count_(now);
                if (b.button == BUTTON_B)
                {
                    if (pv.ready)
                    {
                        pv.ready = false;
                        send_now = true;
                    }
                    else
                    {
                        quit = true;
                    }
                }
                else if ((b.button == BUTTON_UP) && (live > 0U))
                {
                    lobby_pick = (uint8_t)((lobby_pick + live - 1U) % live);
                }
                else if ((b.button == BUTTON_DOWN) && (live > 0U))
                {
                    lobby_pick = (uint8_t)((lobby_pick + 1U) % live);
                }
                else if (b.button == BUTTON_A)
                {
                    const cl_peer_t *p = cl_live_peer_(lobby_pick, now);
                    if (p != NULL)
                    {
                        pv.ready = true;
                        memcpy(pv.ready_dst, p->mac, 6U);
                        send_now = true;
                    }
                }
            }
            else if (act && (ui == CL_UI_GAME))
            {
                switch (pv.overlay)
                {
                case CL_OV_PROMO:
                    if (b.button == BUTTON_LEFT)
                    {
                        pv.promo_pick = (uint8_t)((pv.promo_pick + 3U) % 4U);
                    }
                    else if (b.button == BUTTON_RIGHT)
                    {
                        pv.promo_pick = (uint8_t)((pv.promo_pick + 1U) % 4U);
                    }
                    else if (b.button == BUTTON_B)
                    {
                        pv.overlay = CL_OV_NONE;
                    }
                    else if ((b.button == BUTTON_A) && cl_my_turn_())
                    {
                        const uint16_t m = (uint16_t)((promo_move & 0x0fffU) | (s_promo_types[pv.promo_pick] << 12));
                        pv.overlay = CL_OV_NONE;
                        sel_sq = CHESS_NO_SQ;
                        cl_play_move_(m);
                        send_now = true;
                        cl_beep_(1400U, 40U);
                    }
                    break;
                case CL_OV_MENU:
                    if (b.button == BUTTON_UP)
                    {
                        pv.menu_pick = (uint8_t)((pv.menu_pick + 3U) % 4U);
                    }
                    else if (b.button == BUTTON_DOWN)
                    {
                        pv.menu_pick = (uint8_t)((pv.menu_pick + 1U) % 4U);
                    }
                    else if (b.button == BUTTON_B)
                    {
                        pv.overlay = CL_OV_NONE;
                    }
                    else if (b.button == BUTTON_A)
                    {
                        pv.overlay = CL_OV_NONE;
                        if ((pv.menu_pick == 1U) && (s_game.result == CL_RES_NONE))
                        {
                            s_game.my_draw_offer_ver = s_game.ver;
                            send_now = true;
                        }
                        else if ((pv.menu_pick == 2U) && (s_game.result == CL_RES_NONE))
                        {
                            pv.overlay = CL_OV_RESIGN;
                        }
                        else if (pv.menu_pick == 3U)
                        {
                            quit = true; /* the game stays in memory */
                        }
                    }
                    break;
                case CL_OV_RESIGN:
                    if (b.button == BUTTON_A)
                    {
                        if (s_game.result == CL_RES_NONE)
                        {
                            s_game.result =
                                (s_game.my_color == CHESS_WHITE) ? CL_RES_WHITE_RESIGNED : CL_RES_BLACK_RESIGNED;
                            ++s_game.ver;
                            send_now = true;
                            cl_beep_(500U, 200U);
                        }
                        pv.overlay = CL_OV_NONE;
                    }
                    else if (b.button == BUTTON_B)
                    {
                        pv.overlay = CL_OV_NONE;
                    }
                    break;
                case CL_OV_DRAW:
                    if (b.button == BUTTON_A)
                    {
                        if (s_game.result == CL_RES_NONE)
                        {
                            s_game.result = CL_RES_DRAW_AGREED;
                            ++s_game.ver;
                            send_now = true;
                        }
                        pv.overlay = CL_OV_NONE;
                    }
                    else if (b.button == BUTTON_B)
                    {
                        s_game.declined_ver = s_game.ver;
                        pv.overlay = CL_OV_NONE;
                    }
                    break;
                default:
                    if (s_game.result != CL_RES_NONE)
                    {
                        /* Game over screen. */
                        if (b.button == BUTTON_A)
                        {
                            pv.ready = true;
                            memcpy(pv.ready_dst, s_game.opp, 6U);
                            send_now = true;
                        }
                        else if (b.button == BUTTON_B)
                        {
                            if (pv.ready)
                            {
                                pv.ready = false;
                                send_now = true;
                            }
                            else
                            {
                                quit = true;
                            }
                        }
                        break;
                    }
                    if (b.button == BUTTON_LEFT)
                    {
                        cx = (uint8_t)((cx + 7U) % 8U);
                    }
                    else if (b.button == BUTTON_RIGHT)
                    {
                        cx = (uint8_t)((cx + 1U) % 8U);
                    }
                    else if (b.button == BUTTON_UP)
                    {
                        cy = (uint8_t)((cy + 7U) % 8U);
                    }
                    else if (b.button == BUTTON_DOWN)
                    {
                        cy = (uint8_t)((cy + 1U) % 8U);
                    }
                    else if (b.button == BUTTON_B)
                    {
                        if (sel_sq != CHESS_NO_SQ)
                        {
                            sel_sq = CHESS_NO_SQ;
                        }
                        else
                        {
                            pv.overlay = CL_OV_MENU;
                            pv.menu_pick = 0U;
                        }
                    }
                    else if (b.button == BUTTON_A)
                    {
                        const uint8_t sq = cl_screen_to_sq_(cx, cy);
                        const uint8_t piece = s_game.pos.sq[sq];
                        if (!cl_my_turn_())
                        {
                            cl_beep_(300U, 60U);
                        }
                        else if (sq == sel_sq)
                        {
                            sel_sq = CHESS_NO_SQ;
                        }
                        else if ((piece != CHESS_EMPTY) && (CHESS_COLOR(piece) == s_game.my_color))
                        {
                            bool movable = false;
                            for (int i = 0; i < s_legal_n; ++i)
                            {
                                if (CHESS_FROM(s_legal[i]) == sq)
                                {
                                    movable = true;
                                    break;
                                }
                            }
                            if (movable)
                            {
                                sel_sq = sq;
                            }
                            else
                            {
                                cl_beep_(300U, 60U);
                            }
                        }
                        else if (sel_sq != CHESS_NO_SQ)
                        {
                            uint16_t found = CHESS_NO_MOVE;
                            for (int i = 0; i < s_legal_n; ++i)
                            {
                                if ((CHESS_FROM(s_legal[i]) == sel_sq) && (CHESS_TO(s_legal[i]) == sq))
                                {
                                    found = s_legal[i];
                                    break;
                                }
                            }
                            if (found == CHESS_NO_MOVE)
                            {
                                cl_beep_(300U, 60U);
                            }
                            else if (CHESS_PROMO(found) != 0U)
                            {
                                promo_move = found;
                                pv.promo_pick = 0U;
                                pv.overlay = CL_OV_PROMO;
                            }
                            else
                            {
                                sel_sq = CHESS_NO_SQ;
                                cl_play_move_(found);
                                send_now = true;
                                cl_beep_(1400U, 40U);
                            }
                        }
                    }
                    break;
                }
            }
        }
        if (quit)
        {
            break;
        }

        now = cl_now_ms_();

        /* ---- Frames from other POOMs ---- */
        cl_inbox_t in;
        while (cl_inbox_pop_(&in))
        {
            if (memcmp(in.src, s_my_mac, 6U) == 0)
            {
                continue;
            }
            const cl_peer_t *p = cl_peer_note_(in.src, in.rssi, &in.pkt, now);
            const cl_pkt_t *pkt = &p->pkt;
            const bool has_game = (pkt->flags & CL_FLAG_GAME) != 0U;
            const bool game_for_me = has_game && ((pkt->flags & CL_FLAG_READY) == 0U) &&
                                     (memcmp(pkt->dst, s_my_mac, 6U) == 0) && (pkt->game_id != 0U);
            redraw = true;

            if (!game_for_me)
            {
                continue;
            }

            if (s_game.valid && (s_game.id == pkt->game_id) && (memcmp(s_game.opp, in.src, 6U) == 0))
            {
                /* Same game: take their copy when it is newer. */
                bool take = pkt->ver > s_game.ver;
                if ((pkt->ver == s_game.ver) &&
                    ((pkt->result != s_game.result) || (pkt->ply != s_game.pos.ply)))
                {
                    if ((pkt->result != CL_RES_NONE) != (s_game.result != CL_RES_NONE))
                    {
                        take = pkt->result != CL_RES_NONE;
                    }
                    else
                    {
                        take = memcmp(in.src, s_my_mac, 6U) < 0;
                    }
                }
                if (take)
                {
                    const uint8_t old_result = s_game.result;
                    const bool moved = cl_adopt_(pkt);
                    if (moved)
                    {
                        sel_sq = CHESS_NO_SQ;
                        if (pv.overlay == CL_OV_PROMO)
                        {
                            pv.overlay = CL_OV_NONE;
                        }
                        cl_beep_(1800U, 50U);
                        if (chess_in_check(&s_game.pos, s_game.pos.side))
                        {
                            cl_beep_(2400U, 80U);
                        }
                    }
                    if ((old_result == CL_RES_NONE) && (s_game.result != CL_RES_NONE))
                    {
                        pv.overlay = CL_OV_NONE;
                        pv.ready = false;
                    }
                }
            }
            else if (pkt->result == CL_RES_NONE)
            {
                /* A game we are not in yet: the one we asked for, or ours after a restart. */
                const bool asked = pv.ready && (memcmp(pv.ready_dst, in.src, 6U) == 0);
                if (asked || !s_game.valid)
                {
                    cl_new_game_(in.src, pkt->game_id, (uint8_t)(pkt->color ^ 1U));
                    (void)cl_adopt_(pkt);
                    pv.ready = false;
                    pv.overlay = CL_OV_NONE;
                    ui = CL_UI_GAME;
                    sel_sq = CHESS_NO_SQ;
                    cx = 4U;
                    cy = 6U;
                    send_now = true;
                    cl_beep_(1500U, 60U);
                    cl_beep_(2000U, 90U);
                }
            }
        }

        /* ---- Start a game when both sides are ready (lower MAC creates it) ---- */
        if (pv.ready)
        {
            const cl_peer_t *p = cl_peer_find_(pv.ready_dst);
            if (cl_peer_alive_(p, now) && ((p->pkt.flags & CL_FLAG_READY) != 0U) &&
                (memcmp(p->pkt.dst, s_my_mac, 6U) == 0) && (memcmp(s_my_mac, p->mac, 6U) < 0))
            {
                uint8_t color = (uint8_t)(esp_random() & 1U);
                if (s_game.valid && (memcmp(s_game.opp, p->mac, 6U) == 0))
                {
                    color = (uint8_t)(s_game.my_color ^ 1U); /* rematch: swap colours */
                }
                uint32_t id = esp_random();
                if (id == 0U)
                {
                    id = 1U;
                }
                cl_new_game_(p->mac, id, color);
                pv.ready = false;
                pv.overlay = CL_OV_NONE;
                ui = CL_UI_GAME;
                sel_sq = CHESS_NO_SQ;
                cx = 4U;
                cy = 6U;
                send_now = true;
                redraw = true;
                cl_beep_(1500U, 60U);
                cl_beep_(2000U, 90U);
            }
        }

        /* ---- Opponent link, draw offers, rematch requests ---- */
        if (ui == CL_UI_GAME)
        {
            const cl_peer_t *opp = cl_peer_find_(s_game.opp);
            const bool alive = cl_peer_alive_(opp, now);
            pv.opp_alive = alive;
            pv.opp_rssi = (opp != NULL) ? opp->rssi : 0;
            const bool same_game = (opp != NULL) && ((opp->pkt.flags & CL_FLAG_GAME) != 0U) &&
                                   (opp->pkt.game_id == s_game.id);
            pv.opp_offers_draw = alive && same_game && (s_game.result == CL_RES_NONE) &&
                                 (opp->pkt.draw_offer_ver == s_game.ver) && (opp->pkt.ver == s_game.ver);
            pv.opp_wants_rematch = alive && ((opp->pkt.flags & CL_FLAG_READY) != 0U) &&
                                   (memcmp(opp->pkt.dst, s_my_mac, 6U) == 0);
            if (pv.opp_offers_draw && (pv.overlay == CL_OV_NONE) && (s_game.declined_ver != s_game.ver))
            {
                pv.overlay = CL_OV_DRAW;
                sel_sq = CHESS_NO_SQ;
                redraw = true;
                cl_beep_(2000U, 60U);
            }
            else if ((pv.overlay == CL_OV_DRAW) && !pv.opp_offers_draw)
            {
                pv.overlay = CL_OV_NONE;
                redraw = true;
            }
            if (alive != was_alive)
            {
                was_alive = alive;
                redraw = true;
                if (alive)
                {
                    cl_beep_(1500U, 50U);
                    cl_beep_(2000U, 70U);
                }
                else
                {
                    cl_beep_(600U, 160U);
                }
            }
        }

        /* ---- Send our copy ---- */
        if (send_now || ((int32_t)(now - next_state) >= 0))
        {
            cl_send_state_(pv.ready, pv.ready_dst);
            send_now = false;
            next_state = now + CL_STATE_MS - (CL_STATE_JITTER_MS / 2U) + (esp_random() % CL_STATE_JITTER_MS);
        }

        /* ---- Draw ---- */
        if ((int32_t)(now - next_blink) >= 0)
        {
            blink = !blink;
            next_blink = now + CL_BLINK_MS;
            redraw = true;
        }
        if (redraw)
        {
            if (ui == CL_UI_LOBBY)
            {
                const uint8_t live = cl_live_count_(now);
                if ((live > 0U) && (lobby_pick >= live))
                {
                    lobby_pick = (uint8_t)(live - 1U);
                }
                cl_draw_lobby_(&pv, lobby_pick, now);
            }
            else
            {
                cl_draw_game_(&pv, cx, cy, sel_sq, blink);
            }
            redraw = false;
        }
    }

    cl_finish_(q, true);
}

void menu_chess_link_show(void)
{
    if (xTaskCreate(cl_task_, "chess_link", CL_TASK_STACK, NULL, CL_TASK_PRIO, NULL) != pdPASS)
    {
        cl_draw_status_("Task create", "failed");
        vTaskDelay(pdMS_TO_TICKS(CL_STATUS_HOLD_MS));
        const uint8_t token = 1U;
        (void)poom_sbus_publish(POOM_MENU_RESUME_TOPIC, &token, sizeof(token), 0U);
    }
}
