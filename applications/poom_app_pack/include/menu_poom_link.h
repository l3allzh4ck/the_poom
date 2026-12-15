// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/**
 * @file menu_poom_link.h
 * @brief POOM LINK: two POOMs find each other over ESP-NOW and swap preset messages.
 */

#ifndef MENU_POOM_LINK_H
#define MENU_POOM_LINK_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Opens POOM LINK.
 *
 * Every POOM running the app sends a small hello over ESP-NOW four times a
 * second on Wi-Fi channel 6. The screen shows the other POOM, how strongly
 * each side hears the other and how many hellos were lost, so the app doubles
 * as a range test. LEFT/RIGHT pick a preset message, A sends it (the other POOM
 * beeps and confirms), UP/DOWN switch between POOMs when more than one is in
 * range, and B goes back to the menu. Wi-Fi is turned off again on exit.
 *
 * @return void
 */
void menu_poom_link_show(void);

#ifdef __cplusplus
}
#endif

#endif /* MENU_POOM_LINK_H */
