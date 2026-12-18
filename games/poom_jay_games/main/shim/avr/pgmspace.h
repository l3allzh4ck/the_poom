/*
 * SPDX-License-Identifier: MIT
 *
 * AVR program-memory helpers for the POOM. On the ESP32-C5, constant data is
 * read straight from flash, so PROGMEM is empty and the pgm_read_*() helpers
 * are plain reads.
 *
 * One AVR habit needs care: games keep tables of pointers (strings, sprites)
 * and read them with pgm_read_word(), because AVR pointers are 16 bits. Here
 * pointers are 32 bits, so when the thing being read is itself a pointer the
 * whole pointer is read. Everything else is read with the AVR size.
 */
#pragma once

#include <stdint.h>
#include <string.h>

#define PROGMEM
#define PGM_P const char *
#define PGM_VOID_P const void *
#define PSTR(s) (s)

#ifdef __cplusplus
#include <type_traits>

namespace jay_pgm
{
template <typename T>
static inline T read_raw_(const void *p)
{
    T v;
    memcpy(&v, p, sizeof(v));
    return v;
}

template <typename P>
static inline auto read_word(const P *p)
{
    using T = typename std::remove_cv<P>::type;
    if constexpr (std::is_pointer<T>::value)
    {
        return *p; /* a table of pointers: read the whole pointer */
    }
    else
    {
        return read_raw_<uint16_t>(p);
    }
}

template <typename P>
static inline auto read_dword(const P *p)
{
    using T = typename std::remove_cv<P>::type;
    if constexpr (std::is_pointer<T>::value)
    {
        return *p;
    }
    else
    {
        return read_raw_<uint32_t>(p);
    }
}

template <typename P>
static inline const void *read_ptr(const P *p)
{
    using T = typename std::remove_cv<P>::type;
    if constexpr (std::is_pointer<T>::value)
    {
        return (const void *)*p;
    }
    else
    {
        return read_raw_<const void *>(p);
    }
}
} // namespace jay_pgm

#define pgm_read_byte(p) (jay_pgm::read_raw_<uint8_t>((const void *)(p)))
#define pgm_read_byte_near(p) pgm_read_byte(p)
#define pgm_read_word(p) (jay_pgm::read_word(p))
#define pgm_read_word_near(p) pgm_read_word(p)
#define pgm_read_dword(p) (jay_pgm::read_dword(p))
#define pgm_read_float(p) (jay_pgm::read_raw_<float>((const void *)(p)))
#define pgm_read_ptr(p) ((void *)jay_pgm::read_ptr(p))
#else
#define pgm_read_byte(p) (*(const uint8_t *)(p))
#define pgm_read_word(p) (*(const uint16_t *)(p))
#define pgm_read_dword(p) (*(const uint32_t *)(p))
#define pgm_read_float(p) (*(const float *)(p))
#define pgm_read_ptr(p) (*(void *const *)(p))
#endif

#define memcpy_P memcpy
#define memcmp_P memcmp
#define strcpy_P strcpy
#define strncpy_P strncpy
#define strcat_P strcat
#define strncat_P strncat
#define strcmp_P strcmp
#define strncmp_P strncmp
#define strlen_P strlen
#define strchr_P strchr
#define sprintf_P sprintf
#define snprintf_P snprintf
