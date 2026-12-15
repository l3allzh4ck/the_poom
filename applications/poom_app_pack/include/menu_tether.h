// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/**
 * @file menu_tether.h
 * @brief TETHER: two climbers on one rope, swinging right as far as they can.
 */

#ifndef MENU_TETHER_H
#define MENU_TETHER_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Opens TETHER.
 *
 * Two climbers are tied together by a short rope under a line of hanging
 * rings. A climber holds a ring for as long as its button is held. Let go
 * and it drops, then swings round its partner on the rope, and holding the
 * button again grabs the next ring it passes. If both let go at once they
 * fall and the run ends. Birds and falling rocks knock a climber loose.
 *
 * Solo controls: LEFT is the solid climber, A is the hollow one. HARD adds a
 * grip bar for each climber that drains while it holds on.
 *
 * @return void
 */
void menu_tether_show(void);

#ifdef __cplusplus
}
#endif

#endif /* MENU_TETHER_H */
