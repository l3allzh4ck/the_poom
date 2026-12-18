/*
 * SPDX-License-Identifier: MIT
 *
 * Arduboy FX flash-chip calls for the POOM. The game's FX data (fxdata.bin)
 * is built into this image, so an FX address is simply an offset into it.
 * Reads past the end give zeros instead of reading stray memory.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "Arduino.h"

typedef uint32_t uint24_t;

#ifdef __cplusplus
extern "C" {
#endif
extern const uint8_t _binary_fxdata_bin_start[];
extern const uint8_t _binary_fxdata_bin_end[];
#ifdef __cplusplus
}

struct FX
{
    static inline uint32_t pos_ = 0U;

    static size_t size_() { return (size_t)(_binary_fxdata_bin_end - _binary_fxdata_bin_start); }

    static void begin(uint16_t) {}
    static void begin(uint16_t, uint16_t) {}

    static void readDataBytes(uint24_t address, uint8_t *buffer, size_t length)
    {
        const size_t total = size_();
        size_t n = 0U;
        if (address < total)
        {
            n = total - address;
            if (n > length)
            {
                n = length;
            }
            memcpy(buffer, &_binary_fxdata_bin_start[address], n);
        }
        if (n < length)
        {
            memset(&buffer[n], 0, length - n);
        }
    }

    static void seekData(uint24_t address) { pos_ = address; }

    static uint8_t readPendingUInt8()
    {
        const uint8_t v = (pos_ < size_()) ? _binary_fxdata_bin_start[pos_] : 0U;
        pos_++;
        return v;
    }

    static uint8_t readEnd() { return readPendingUInt8(); }

    static void display() { pr_display(Arduboy2Base::sBuffer); }
    static void display(bool clear)
    {
        pr_display(Arduboy2Base::sBuffer);
        if (clear)
        {
            memset(Arduboy2Base::sBuffer, 0, sizeof(Arduboy2Base::sBuffer));
        }
    }
};
#endif
