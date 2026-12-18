/*
 * SPDX-License-Identifier: MIT
 *
 * The parts of the Arduino (AVR) core that Jay's games use, for the POOM.
 * Behaviour follows the AVR core where the games could tell a difference:
 * random() gives the same numbers as on an Arduboy, min()/max()/abs() take
 * mixed types like the AVR macros, and char is signed (set with
 * -fsigned-char in main/CMakeLists.txt).
 */
#pragma once

#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "avr/pgmspace.h"
#include "jh_hw.h"

#ifdef __cplusplus
#include <cmath>
#include <cstdlib>
#include <type_traits>
#endif

typedef uint8_t byte;
typedef bool boolean;

#define HIGH 0x1
#define LOW 0x0
#define F_CPU 16000000UL

#ifndef PI
#define PI 3.1415926535897932384626433832795
#endif
#define HALF_PI 1.5707963267948966192313216916398
#define TWO_PI 6.283185307179586476925286766559
#define DEG_TO_RAD 0.017453292519943295769236907684886
#define RAD_TO_DEG 57.295779513082320876798154814105

#ifndef _BV
#define _BV(b) (1UL << (b))
#endif
#define bit(b) (1UL << (b))
#define bitRead(value, b) (((value) >> (b)) & 0x01)
#define bitSet(value, b) ((value) |= (1UL << (b)))
#define bitClear(value, b) ((value) &= ~(1UL << (b)))
#define bitWrite(value, b, bitvalue) ((bitvalue) ? bitSet(value, b) : bitClear(value, b))
#define lowByte(w) ((uint8_t)((w) & 0xff))
#define highByte(w) ((uint8_t)((w) >> 8))
#define radians(deg) ((deg) * DEG_TO_RAD)
#define degrees(rad) ((rad) * RAD_TO_DEG)
#define sq(x) ((x) * (x))

/* Arduboy2 uses this to drop the USB code; the POOM has none to drop. */
#define ARDUBOY_NO_USB

static inline unsigned long millis(void) { return jh_millis(); }
static inline unsigned long micros(void) { return jh_micros(); }
static inline void delay(unsigned long ms) { jh_delay_ms((uint32_t)ms); }
static inline void delayMicroseconds(unsigned int us) { jh_delay_ms((us + 999U) / 1000U); }
static inline void yield(void) { jh_idle(); }

/* Number to text, as in the AVR C library (not in every C library). */
#ifdef __cplusplus
extern "C" {
#endif
char *jay_ltoa(long value, char *buf, int radix);
char *jay_ultoa(unsigned long value, char *buf, int radix);
#ifdef __cplusplus
}
#endif
static inline char *jay_itoa(int value, char *buf, int radix) { return jay_ltoa(value, buf, radix); }
static inline char *jay_utoa(unsigned value, char *buf, int radix) { return jay_ultoa(value, buf, radix); }
#define itoa jay_itoa
#define utoa jay_utoa
#define ltoa jay_ltoa
#define ultoa jay_ultoa

#ifdef __cplusplus

/* AVR min()/max()/constrain() are macros that take mixed types. */
template <typename A, typename B>
constexpr auto min(const A &a, const B &b) -> typename std::decay<decltype(true ? a : b)>::type
{
    return (a < b) ? a : b;
}
template <typename A, typename B>
constexpr auto max(const A &a, const B &b) -> typename std::decay<decltype(true ? a : b)>::type
{
    return (a > b) ? a : b;
}
template <typename T, typename L, typename H>
constexpr auto constrain(const T &amt, const L &low, const H &high)
    -> typename std::decay<decltype(true ? amt : (true ? low : high))>::type
{
    return (amt < low) ? low : ((amt > high) ? high : amt);
}

/* abs() for every type, like the AVR macro (the C library covers the signed
 * and floating types; this covers the unsigned ones). */
using std::abs;
template <typename T,
          typename std::enable_if<std::is_unsigned<T>::value && !std::is_same<T, bool>::value, int>::type = 0>
constexpr T abs(T x)
{
    return x;
}

/* random() as on the Arduboy: AVR libc's generator, so a seed gives the same
 * numbers as it did on the Arduboy. */
long jay_avr_random(void);
void jay_avr_srandom(unsigned long seed);
static inline long random(long howbig)
{
    return (howbig == 0) ? 0 : (jay_avr_random() % howbig);
}
static inline long random(long howsmall, long howbig)
{
    if (howsmall >= howbig)
    {
        return howsmall;
    }
    return random(howbig - howsmall) + howsmall;
}
static inline void randomSeed(unsigned long seed)
{
    if (seed != 0)
    {
        jay_avr_srandom(seed);
    }
}

/* F("text"): a string kept in flash. */
class __FlashStringHelper;
#define F(string_literal) (reinterpret_cast<const __FlashStringHelper *>(PSTR(string_literal)))

#endif /* __cplusplus */
