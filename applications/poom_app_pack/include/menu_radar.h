// SPDX-License-Identifier: MIT
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Opens THE MAKER > RADAR.
 *
 * Receives an RD-03D 24 GHz radar node (the Wired Hatters wireless radar
 * module, open firmware github.com/Billi-Green/Radar) over ESP-NOW on
 * channel 1 and draws up to three targets on a live 2D cone view.
 * The radar is a passive presence sensor; the POOM only listens and sends
 * the node's own START/STOP commands.
 */
void menu_radar_show(void);

#ifdef __cplusplus
}
#endif
