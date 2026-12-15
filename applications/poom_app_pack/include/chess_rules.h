// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/**
 * @file chess_rules.h
 * @brief Small chess rules engine: legal moves, check, game end. No AI.
 *
 * Squares run 0..63 as rank * 8 + file, so a1 = 0, h1 = 7, a8 = 56.
 * A move packs from (bits 0-5), to (bits 6-11) and the promotion piece
 * (bits 12-14, 0 when the move is not a promotion) into 16 bits.
 */

#ifndef CHESS_RULES_H
#define CHESS_RULES_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CHESS_EMPTY (0U)
#define CHESS_PAWN (1U)
#define CHESS_KNIGHT (2U)
#define CHESS_BISHOP (3U)
#define CHESS_ROOK (4U)
#define CHESS_QUEEN (5U)
#define CHESS_KING (6U)
#define CHESS_BLACK_FLAG (8U)
#define CHESS_TYPE(p) ((uint8_t)((p) & 7U))
#define CHESS_COLOR(p) ((uint8_t)(((p) & CHESS_BLACK_FLAG) ? 1U : 0U))

#define CHESS_WHITE (0U)
#define CHESS_BLACK (1U)

#define CHESS_CASTLE_WK (1U)
#define CHESS_CASTLE_WQ (2U)
#define CHESS_CASTLE_BK (4U)
#define CHESS_CASTLE_BQ (8U)

#define CHESS_NO_SQ (0xffU)
#define CHESS_NO_MOVE (0xffffU)
#define CHESS_MAX_MOVES (256U)

#define CHESS_MOVE(from, to, promo) ((uint16_t)((from) | ((to) << 6) | ((promo) << 12)))
#define CHESS_FROM(m) ((uint8_t)((m) & 63U))
#define CHESS_TO(m) ((uint8_t)(((m) >> 6) & 63U))
#define CHESS_PROMO(m) ((uint8_t)(((m) >> 12) & 7U))

typedef struct
{
    uint8_t sq[64];    /* piece codes */
    uint8_t side;      /* side to move */
    uint8_t castle;    /* CHESS_CASTLE_* bits still allowed */
    uint8_t ep;        /* en passant target square or CHESS_NO_SQ */
    uint8_t halfmove;  /* plies since the last capture or pawn move */
    uint16_t ply;      /* plies played since the start */
} chess_pos_t;

void chess_pos_start(chess_pos_t *pos);

/** @brief Fills @p moves (CHESS_MAX_MOVES entries) with the legal moves. Returns the count. */
int chess_gen_legal(const chess_pos_t *pos, uint16_t *moves);

/** @brief Plays @p m (must be legal). */
void chess_make_move(chess_pos_t *pos, uint16_t m);

bool chess_in_check(const chess_pos_t *pos, uint8_t side);

/** @brief True when neither side can ever mate (K v K, K+minor v K, K+B v K+B same colour). */
bool chess_insufficient(const chess_pos_t *pos);

/** @brief Hash of the board, side, castling and en passant square, for repetitions. */
uint32_t chess_pos_hash(const chess_pos_t *pos);

/** @brief Writes a move like "e2-e4", "e7xd8Q" (capture shown when @p pos is the position before). */
void chess_move_str(const chess_pos_t *before, uint16_t m, char out[8]);

#ifdef __cplusplus
}
#endif

#endif /* CHESS_RULES_H */
