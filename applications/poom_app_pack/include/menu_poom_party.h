// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM
//
// Authorised testing only. POOM Party is a two-device Wi-Fi exercise (evil twin +
// targeted deauth + optional upstream pass-through) intended for networks and
// clients you own or are explicitly authorised to assess, in a controlled lab.

#ifndef MENU_POOM_PARTY_H
#define MENU_POOM_PARTY_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Starts the POOM Party menu app (BEAST > POOM PARTY).
 *
 * One app, two roles chosen on-device after two POOMs pair over ESP-NOW:
 *   - TWIN: karma-style clone that a probing client joins, with optional
 *           upstream pass-through (NAPT) so the client's connection works.
 *   - EVIL: targeted per-client deauth that pushes a chosen client off its
 *           real AP so it roams onto the clone; stops and guards once Twin
 *           confirms the client joined.
 *
 * @return void
 */
void menu_poom_party_init(void);

#ifdef __cplusplus
}
#endif

#endif /* MENU_POOM_PARTY_H */
