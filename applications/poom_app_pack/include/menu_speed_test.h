// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

#ifndef MENU_SPEED_TEST_H
#define MENU_SPEED_TEST_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Opens the Wi-Fi speed test.
 *
 * Joins a saved Wi-Fi profile and measures ping, download and upload against
 * speed.cloudflare.com over HTTPS, with a live speedometer and a result card.
 * Returns straight away; the app runs in its own task and publishes the menu
 * resume topic when the user leaves it.
 */
void menu_speed_test_show(void);

#ifdef __cplusplus
}
#endif

#endif /* MENU_SPEED_TEST_H */
