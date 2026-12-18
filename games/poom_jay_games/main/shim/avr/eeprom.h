/*
 * SPDX-License-Identifier: MIT
 *
 * AVR libc EEPROM calls for the POOM, on the same 1 KB EEPROM copy as the
 * EEPROM object (see EEPROM.h). Addresses are the AVR ones.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "EEPROM.h"

#define EEMEM

static inline size_t jay_ee_addr_(const volatile void *p) { return (size_t)(uintptr_t)p; }

static inline uint8_t eeprom_read_byte(const uint8_t *p) { return jay_ee_read(jay_ee_addr_(p)); }
static inline uint16_t eeprom_read_word(const uint16_t *p)
{
    const size_t a = jay_ee_addr_(p);
    return (uint16_t)(jay_ee_read(a) | ((uint16_t)jay_ee_read(a + 1) << 8));
}
static inline uint32_t eeprom_read_dword(const uint32_t *p)
{
    const size_t a = jay_ee_addr_(p);
    return (uint32_t)jay_ee_read(a) | ((uint32_t)jay_ee_read(a + 1) << 8) | ((uint32_t)jay_ee_read(a + 2) << 16) |
           ((uint32_t)jay_ee_read(a + 3) << 24);
}
static inline void eeprom_read_block(void *dst, const void *src, size_t n)
{
    for (size_t i = 0; i < n; i++)
    {
        ((uint8_t *)dst)[i] = jay_ee_read(jay_ee_addr_(src) + i);
    }
}
static inline void eeprom_write_byte(uint8_t *p, uint8_t v) { jay_ee_write(jay_ee_addr_(p), v); }
static inline void eeprom_write_word(uint16_t *p, uint16_t v)
{
    const size_t a = jay_ee_addr_(p);
    jay_ee_write(a, (uint8_t)v);
    jay_ee_write(a + 1, (uint8_t)(v >> 8));
}
static inline void eeprom_write_dword(uint32_t *p, uint32_t v)
{
    const size_t a = jay_ee_addr_(p);
    for (size_t i = 0; i < 4; i++)
    {
        jay_ee_write(a + i, (uint8_t)(v >> (8 * i)));
    }
}
static inline void eeprom_write_block(const void *src, void *dst, size_t n)
{
    for (size_t i = 0; i < n; i++)
    {
        jay_ee_write(jay_ee_addr_(dst) + i, ((const uint8_t *)src)[i]);
    }
}
#define eeprom_update_byte eeprom_write_byte
#define eeprom_update_word eeprom_write_word
#define eeprom_update_dword eeprom_write_dword
#define eeprom_update_block eeprom_write_block
