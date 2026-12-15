// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM

/**
 * @file menu_shadow_tag.h
 * @brief SHADOW TAG: tilt-ball hide and seek in the dark.
 */

#ifndef MENU_SHADOW_TAG_H
#define MENU_SHADOW_TAG_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Opens SHADOW TAG.
 *
 * Tilt the POOM to roll a ball round a world a bit bigger than the screen,
 * made of boxes, walls and rooms with wide doorways, new every round. The
 * screen follows your ball. A light travels with whoever is seeking: it fades
 * out with distance and the walls cast hard shadows, so the seeker only sees
 * what the light reaches, walls included.
 *
 * FIND: the computer ball hides in the dark and runs when your light lands
 * on it. Roll into it to tag it.
 * HIDE: the computer ball carries the light and hunts you. Stay out of its
 * light for 60 seconds.
 *
 * @return void
 */
void menu_shadow_tag_show(void);

#ifdef __cplusplus
}
#endif

#endif /* MENU_SHADOW_TAG_H */
