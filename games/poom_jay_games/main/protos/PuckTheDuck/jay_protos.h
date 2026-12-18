/*
 * SPDX-License-Identifier: MIT
 *
 * Puck The Duck calls sx() and sy() with plain numbers, like sx(2). On the
 * Arduboy an int is 16 bits, so that is exactly the int16_t version. On the
 * POOM an int is 32 bits and the call would be ambiguous between the
 * int16_t and float versions, so pass ints to the int16_t version, as the
 * Arduboy does.
 */
#pragma once

#include <stdint.h>

int16_t sx(int16_t x);
int16_t sy(int16_t y);
inline int16_t sx(int x) { return sx((int16_t)x); }
inline int16_t sy(int y) { return sy((int16_t)y); }
