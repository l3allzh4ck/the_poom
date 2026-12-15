// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/**
 * @file menu_chess_link.h
 * @brief CHESS LINK: two POOMs play chess against each other over ESP-NOW.
 */

#ifndef MENU_CHESS_LINK_H
#define MENU_CHESS_LINK_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Opens CHESS LINK.
 *
 * Both POOMs open the app, pick each other and press A. The game state goes
 * out over ESP-NOW on Wi-Fi channel 6 four times a second, so a move that is
 * missed arrives with the next frame and a POOM that left the app or restarted
 * picks the game up again from the other one. The game stays in memory when
 * the app is closed, until the POOM restarts.
 *
 * @return void
 */
void menu_chess_link_show(void);

#ifdef __cplusplus
}
#endif

#endif /* MENU_CHESS_LINK_H */
