/*
 * SPDX-License-Identifier: MIT
 *
 * AVR program-memory helpers for the POOM. On the ESP32-C5 constant data is
 * read straight from flash like any other memory, so these are plain reads.
 *
 * pgm_read_word() and pgm_read_ptr() read the value at its own size. On the
 * Arduboy a pointer is 16 bits, so games keep tables of string pointers and
 * read them with pgm_read_word(); a 16-bit read here would cut a 32-bit
 * pointer in half.
 */
#pragma once

#include <stdint.h>

#define PROGMEM
#define PSTR(s) (s)
#define pgm_read_byte(p)  ((uint8_t)(*(const uint8_t *)(p)))
#define pgm_read_word(p)  (*(p))
#define pgm_read_dword(p) (*(p))
#define pgm_read_ptr(p)   (*(p))
