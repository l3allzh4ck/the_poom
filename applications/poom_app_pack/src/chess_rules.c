// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/**
 * @file chess_rules.c
 * @brief Legal move generation and game-end checks for CHESS LINK.
 */

#include "chess_rules.h"

#include <stdio.h>
#include <string.h>

static const int8_t s_knight_df[8] = {1, 2, 2, 1, -1, -2, -2, -1};
static const int8_t s_knight_dr[8] = {2, 1, -1, -2, -2, -1, 1, 2};
static const int8_t s_king_df[8] = {1, 1, 0, -1, -1, -1, 0, 1};
static const int8_t s_king_dr[8] = {0, 1, 1, 1, 0, -1, -1, -1};
/* Rook directions first (0-3), then bishop directions (4-7). */
static const int8_t s_dir_df[8] = {1, -1, 0, 0, 1, 1, -1, -1};
static const int8_t s_dir_dr[8] = {0, 0, 1, -1, 1, -1, 1, -1};

static bool on_board_(int f, int r)
{
    return (f >= 0) && (f < 8) && (r >= 0) && (r < 8);
}

void chess_pos_start(chess_pos_t *pos)
{
    static const uint8_t back[8] = {CHESS_ROOK, CHESS_KNIGHT, CHESS_BISHOP, CHESS_QUEEN,
                                    CHESS_KING, CHESS_BISHOP, CHESS_KNIGHT, CHESS_ROOK};
    memset(pos, 0, sizeof(*pos));
    for (int f = 0; f < 8; ++f)
    {
        pos->sq[f] = back[f];
        pos->sq[8 + f] = CHESS_PAWN;
        pos->sq[48 + f] = (uint8_t)(CHESS_PAWN | CHESS_BLACK_FLAG);
        pos->sq[56 + f] = (uint8_t)(back[f] | CHESS_BLACK_FLAG);
    }
    pos->side = CHESS_WHITE;
    pos->castle = CHESS_CASTLE_WK | CHESS_CASTLE_WQ | CHESS_CASTLE_BK | CHESS_CASTLE_BQ;
    pos->ep = CHESS_NO_SQ;
}

/* True when @p by attacks square @p sq. */
static bool attacked_(const chess_pos_t *pos, int sq, uint8_t by)
{
    const int f = sq & 7;
    const int r = sq >> 3;
    const uint8_t flag = (by == CHESS_BLACK) ? CHESS_BLACK_FLAG : 0U;

    /* Pawns: a white pawn attacks upward, so it sits one rank below. */
    const int pr = (by == CHESS_WHITE) ? (r - 1) : (r + 1);
    for (int df = -1; df <= 1; df += 2)
    {
        if (on_board_(f + df, pr) && (pos->sq[pr * 8 + f + df] == (uint8_t)(CHESS_PAWN | flag)))
        {
            return true;
        }
    }
    for (int i = 0; i < 8; ++i)
    {
        int nf = f + s_knight_df[i];
        int nr = r + s_knight_dr[i];
        if (on_board_(nf, nr) && (pos->sq[nr * 8 + nf] == (uint8_t)(CHESS_KNIGHT | flag)))
        {
            return true;
        }
        nf = f + s_king_df[i];
        nr = r + s_king_dr[i];
        if (on_board_(nf, nr) && (pos->sq[nr * 8 + nf] == (uint8_t)(CHESS_KING | flag)))
        {
            return true;
        }
    }
    for (int d = 0; d < 8; ++d)
    {
        const uint8_t slider = (d < 4) ? CHESS_ROOK : CHESS_BISHOP;
        int nf = f + s_dir_df[d];
        int nr = r + s_dir_dr[d];
        while (on_board_(nf, nr))
        {
            const uint8_t p = pos->sq[nr * 8 + nf];
            if (p != CHESS_EMPTY)
            {
                if (((p & CHESS_BLACK_FLAG) == flag) &&
                    ((CHESS_TYPE(p) == slider) || (CHESS_TYPE(p) == CHESS_QUEEN)))
                {
                    return true;
                }
                break;
            }
            nf += s_dir_df[d];
            nr += s_dir_dr[d];
        }
    }
    return false;
}

bool chess_in_check(const chess_pos_t *pos, uint8_t side)
{
    const uint8_t king = (uint8_t)(CHESS_KING | ((side == CHESS_BLACK) ? CHESS_BLACK_FLAG : 0U));
    for (int s = 0; s < 64; ++s)
    {
        if (pos->sq[s] == king)
        {
            return attacked_(pos, s, (uint8_t)(side ^ 1U));
        }
    }
    return false;
}

static void add_pawn_moves_(uint16_t *moves, int *n, int from, int to)
{
    const int r = to >> 3;
    if ((r == 0) || (r == 7))
    {
        for (uint8_t p = CHESS_QUEEN; p >= CHESS_KNIGHT; --p)
        {
            moves[(*n)++] = CHESS_MOVE(from, to, p);
        }
    }
    else
    {
        moves[(*n)++] = CHESS_MOVE(from, to, 0);
    }
}

static int gen_pseudo_(const chess_pos_t *pos, uint16_t *moves)
{
    int n = 0;
    const uint8_t us = pos->side;
    const uint8_t flag = (us == CHESS_BLACK) ? CHESS_BLACK_FLAG : 0U;

    for (int s = 0; s < 64; ++s)
    {
        const uint8_t p = pos->sq[s];
        if ((p == CHESS_EMPTY) || ((p & CHESS_BLACK_FLAG) != flag))
        {
            continue;
        }
        const int f = s & 7;
        const int r = s >> 3;
        switch (CHESS_TYPE(p))
        {
        case CHESS_PAWN:
        {
            const int dir = (us == CHESS_WHITE) ? 1 : -1;
            const int start = (us == CHESS_WHITE) ? 1 : 6;
            const int r1 = r + dir;
            if (on_board_(f, r1) && (pos->sq[r1 * 8 + f] == CHESS_EMPTY))
            {
                add_pawn_moves_(moves, &n, s, r1 * 8 + f);
                const int r2 = r + 2 * dir;
                if ((r == start) && (pos->sq[r2 * 8 + f] == CHESS_EMPTY))
                {
                    moves[n++] = CHESS_MOVE(s, r2 * 8 + f, 0);
                }
            }
            for (int df = -1; df <= 1; df += 2)
            {
                if (!on_board_(f + df, r1))
                {
                    continue;
                }
                const int t = r1 * 8 + f + df;
                const uint8_t q = pos->sq[t];
                if ((q != CHESS_EMPTY) && ((q & CHESS_BLACK_FLAG) != flag))
                {
                    add_pawn_moves_(moves, &n, s, t);
                }
                else if ((q == CHESS_EMPTY) && (t == pos->ep))
                {
                    moves[n++] = CHESS_MOVE(s, t, 0);
                }
            }
            break;
        }
        case CHESS_KNIGHT:
        case CHESS_KING:
        {
            const int8_t *df = (CHESS_TYPE(p) == CHESS_KNIGHT) ? s_knight_df : s_king_df;
            const int8_t *dr = (CHESS_TYPE(p) == CHESS_KNIGHT) ? s_knight_dr : s_king_dr;
            for (int i = 0; i < 8; ++i)
            {
                const int nf = f + df[i];
                const int nr = r + dr[i];
                if (!on_board_(nf, nr))
                {
                    continue;
                }
                const uint8_t q = pos->sq[nr * 8 + nf];
                if ((q == CHESS_EMPTY) || ((q & CHESS_BLACK_FLAG) != flag))
                {
                    moves[n++] = CHESS_MOVE(s, nr * 8 + nf, 0);
                }
            }
            if (CHESS_TYPE(p) == CHESS_KING)
            {
                const int home = (us == CHESS_WHITE) ? 4 : 60;
                const uint8_t them = (uint8_t)(us ^ 1U);
                const uint8_t ks = (us == CHESS_WHITE) ? CHESS_CASTLE_WK : CHESS_CASTLE_BK;
                const uint8_t qs = (us == CHESS_WHITE) ? CHESS_CASTLE_WQ : CHESS_CASTLE_BQ;
                if ((s == home) && !attacked_(pos, home, them))
                {
                    if ((pos->castle & ks) && (pos->sq[home + 1] == CHESS_EMPTY) &&
                        (pos->sq[home + 2] == CHESS_EMPTY) && (pos->sq[home + 3] == (uint8_t)(CHESS_ROOK | flag)) &&
                        !attacked_(pos, home + 1, them) && !attacked_(pos, home + 2, them))
                    {
                        moves[n++] = CHESS_MOVE(home, home + 2, 0);
                    }
                    if ((pos->castle & qs) && (pos->sq[home - 1] == CHESS_EMPTY) &&
                        (pos->sq[home - 2] == CHESS_EMPTY) && (pos->sq[home - 3] == CHESS_EMPTY) &&
                        (pos->sq[home - 4] == (uint8_t)(CHESS_ROOK | flag)) &&
                        !attacked_(pos, home - 1, them) && !attacked_(pos, home - 2, them))
                    {
                        moves[n++] = CHESS_MOVE(home, home - 2, 0);
                    }
                }
            }
            break;
        }
        default:
        {
            const uint8_t t = CHESS_TYPE(p);
            const int d0 = (t == CHESS_BISHOP) ? 4 : 0;
            const int d1 = (t == CHESS_ROOK) ? 4 : 8;
            for (int d = d0; d < d1; ++d)
            {
                int nf = f + s_dir_df[d];
                int nr = r + s_dir_dr[d];
                while (on_board_(nf, nr))
                {
                    const uint8_t q = pos->sq[nr * 8 + nf];
                    if (q == CHESS_EMPTY)
                    {
                        moves[n++] = CHESS_MOVE(s, nr * 8 + nf, 0);
                    }
                    else
                    {
                        if ((q & CHESS_BLACK_FLAG) != flag)
                        {
                            moves[n++] = CHESS_MOVE(s, nr * 8 + nf, 0);
                        }
                        break;
                    }
                    nf += s_dir_df[d];
                    nr += s_dir_dr[d];
                }
            }
            break;
        }
        }
    }
    return n;
}

void chess_make_move(chess_pos_t *pos, uint16_t m)
{
    const int from = CHESS_FROM(m);
    const int to = CHESS_TO(m);
    const uint8_t p = pos->sq[from];
    const uint8_t flag = p & CHESS_BLACK_FLAG;
    const bool capture = pos->sq[to] != CHESS_EMPTY;

    pos->sq[to] = p;
    pos->sq[from] = CHESS_EMPTY;

    if (CHESS_TYPE(p) == CHESS_PAWN)
    {
        if (to == pos->ep)
        {
            /* En passant: the captured pawn sits beside the moving pawn. */
            pos->sq[(from & ~7) | (to & 7)] = CHESS_EMPTY;
        }
        if (CHESS_PROMO(m) != 0U)
        {
            pos->sq[to] = (uint8_t)(CHESS_PROMO(m) | flag);
        }
    }
    else if ((CHESS_TYPE(p) == CHESS_KING) && ((to - from == 2) || (from - to == 2)))
    {
        const int rook_from = (to > from) ? (from + 3) : (from - 4);
        const int rook_to = (to > from) ? (from + 1) : (from - 1);
        pos->sq[rook_to] = pos->sq[rook_from];
        pos->sq[rook_from] = CHESS_EMPTY;
    }

    pos->ep = CHESS_NO_SQ;
    if ((CHESS_TYPE(p) == CHESS_PAWN) && ((to - from == 16) || (from - to == 16)))
    {
        pos->ep = (uint8_t)((from + to) / 2);
    }

    /* Any move from or to a corner or king square ends those castling rights. */
    static const struct
    {
        uint8_t sq;
        uint8_t mask;
    } s_rights[] = {
        {0, CHESS_CASTLE_WQ}, {4, CHESS_CASTLE_WK | CHESS_CASTLE_WQ}, {7, CHESS_CASTLE_WK},
        {56, CHESS_CASTLE_BQ}, {60, CHESS_CASTLE_BK | CHESS_CASTLE_BQ}, {63, CHESS_CASTLE_BK},
    };
    for (size_t i = 0; i < sizeof(s_rights) / sizeof(s_rights[0]); ++i)
    {
        if ((from == s_rights[i].sq) || (to == s_rights[i].sq))
        {
            pos->castle &= (uint8_t)~s_rights[i].mask;
        }
    }

    pos->halfmove = (capture || (CHESS_TYPE(p) == CHESS_PAWN)) ? 0U
                    : ((pos->halfmove < 255U) ? (uint8_t)(pos->halfmove + 1U) : 255U);
    pos->side ^= 1U;
    ++pos->ply;
}

int chess_gen_legal(const chess_pos_t *pos, uint16_t *moves)
{
    uint16_t pseudo[CHESS_MAX_MOVES];
    const int n = gen_pseudo_(pos, pseudo);
    int legal = 0;
    for (int i = 0; i < n; ++i)
    {
        chess_pos_t next = *pos;
        chess_make_move(&next, pseudo[i]);
        if (!chess_in_check(&next, pos->side))
        {
            moves[legal++] = pseudo[i];
        }
    }
    return legal;
}

bool chess_insufficient(const chess_pos_t *pos)
{
    int minors = 0;
    int bishops[2] = {0, 0};
    int bishop_sq_color[2] = {-1, -1};
    for (int s = 0; s < 64; ++s)
    {
        const uint8_t t = CHESS_TYPE(pos->sq[s]);
        if ((t == CHESS_PAWN) || (t == CHESS_ROOK) || (t == CHESS_QUEEN))
        {
            return false;
        }
        if ((t == CHESS_KNIGHT) || (t == CHESS_BISHOP))
        {
            ++minors;
        }
        if (t == CHESS_BISHOP)
        {
            const int c = CHESS_COLOR(pos->sq[s]);
            ++bishops[c];
            bishop_sq_color[c] = ((s & 7) + (s >> 3)) & 1;
        }
    }
    if (minors <= 1)
    {
        return true;
    }
    return (minors == 2) && (bishops[0] == 1) && (bishops[1] == 1) && (bishop_sq_color[0] == bishop_sq_color[1]);
}

uint32_t chess_pos_hash(const chess_pos_t *pos)
{
    uint32_t h = 2166136261U;
    for (int s = 0; s < 64; ++s)
    {
        h = (h ^ pos->sq[s]) * 16777619U;
    }
    h = (h ^ pos->side) * 16777619U;
    h = (h ^ pos->castle) * 16777619U;
    h = (h ^ pos->ep) * 16777619U;
    return h;
}

void chess_move_str(const chess_pos_t *before, uint16_t m, char out[8])
{
    static const char s_promo[8] = {' ', ' ', 'N', 'B', 'R', 'Q', ' ', ' '};
    const int from = CHESS_FROM(m);
    const int to = CHESS_TO(m);
    char sep = '-';
    if (before != NULL)
    {
        const uint8_t p = before->sq[from];
        if ((before->sq[to] != CHESS_EMPTY) || ((CHESS_TYPE(p) == CHESS_PAWN) && (to == before->ep)))
        {
            sep = 'x';
        }
    }
    out[0] = (char)('a' + (from & 7));
    out[1] = (char)('1' + (from >> 3));
    out[2] = sep;
    out[3] = (char)('a' + (to & 7));
    out[4] = (char)('1' + (to >> 3));
    out[5] = (CHESS_PROMO(m) != 0U) ? s_promo[CHESS_PROMO(m)] : '\0';
    out[6] = '\0';
    out[7] = '\0';
}
