/*
 * SPDX-License-Identifier: MIT
 *
 * AVR EEPROM calls for the POOM. Values are kept in the POOM's NVS
 * (namespace "pocketrkt"), one entry per EEPROM address, so a game's saves
 * survive a restart.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

uint32_t eeprom_read_dword(const uint32_t *addr);
void eeprom_update_dword(uint32_t *addr, uint32_t value);

#ifdef __cplusplus
}
#endif
