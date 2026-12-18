/*
 * SPDX-License-Identifier: MIT
 *
 * The Arduino EEPROM object for the POOM. The 1 KB EEPROM is a copy in RAM
 * that is kept in NVS (the game's own namespace); changes are written a
 * moment after the last one, and before going back to the POOM menu.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "jh_hw.h"

#ifdef __cplusplus
extern "C" {
#endif
uint8_t jay_ee_read(size_t addr);
void jay_ee_write(size_t addr, uint8_t value);
#ifdef __cplusplus
}

class EEPROMClass
{
public:
    uint8_t read(int addr) { return jay_ee_read((size_t)addr); }
    void write(int addr, uint8_t value) { jay_ee_write((size_t)addr, value); }
    void update(int addr, uint8_t value) { jay_ee_write((size_t)addr, value); }
    uint16_t length() { return (uint16_t)JH_EEPROM_BYTES; }

    template <typename T>
    T &get(int addr, T &t)
    {
        uint8_t *p = (uint8_t *)&t;
        for (size_t i = 0; i < sizeof(T); i++)
        {
            p[i] = jay_ee_read((size_t)addr + i);
        }
        return t;
    }

    template <typename T>
    const T &put(int addr, const T &t)
    {
        const uint8_t *p = (const uint8_t *)&t;
        for (size_t i = 0; i < sizeof(T); i++)
        {
            jay_ee_write((size_t)addr + i, p[i]);
        }
        return t;
    }
};

[[maybe_unused]] static EEPROMClass EEPROM;
#endif
