/*
 * SPDX-License-Identifier: CC0-1.0
 *
 * The ArduboyFX API that Jay's games use, for the POOM. On an Arduboy FX the
 * art sits on a flash chip; here the game's fxdata file is built into the
 * .bin and read straight from flash. Addresses are the ones in the game's
 * fxdata.h (counted from the start of its data). The save block is kept in
 * NVS instead of the FX chip.
 *
 * Constants and drawBitmap() follow ArduboyFX by Mr.Blinky (CC0, see
 * THIRD_PARTY.md).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "Arduboy2.h"

typedef uint32_t uint24_t;

constexpr uint8_t dbfWhiteBlack = 0;   // bitmap is used as mask
constexpr uint8_t dbfInvert = 1;       // bitmap is exclusive or-ed with display
constexpr uint8_t dbfBlack = 2;        // bitmap will be blackened
constexpr uint8_t dbfReverseBlack = 3; // reverses bitmap data
constexpr uint8_t dbfMasked = 4;       // bitmap contains mask data
constexpr uint8_t dbfFlip = 5;         // mirror bitmap
constexpr uint8_t dbfExtraRow = 7;     // ignored (internal use)
constexpr uint8_t dbfEndFrame = 6;     // last bitmap image of a frame
constexpr uint8_t dbfLastFrame = 7;    // last bitmap image of the last frame

constexpr uint8_t dbmBlack = (1 << dbfReverseBlack) | (1 << dbfBlack) | (1 << dbfWhiteBlack);
constexpr uint8_t dbmWhite = (1 << dbfWhiteBlack);
constexpr uint8_t dbmInvert = (1 << dbfInvert);
constexpr uint8_t dbmFlip = (1 << dbfFlip);
constexpr uint8_t dbmNormal = 0;
constexpr uint8_t dbmOverwrite = 0;
constexpr uint8_t dbmReverse = (1 << dbfReverseBlack);
constexpr uint8_t dbmMasked = (1 << dbfMasked);
constexpr uint8_t dbmEndFrame = (1 << dbfEndFrame);
constexpr uint8_t dbmLastFrame = (1 << dbfLastFrame);

class FX
{
public:
    static void begin() {}
    static void begin(uint16_t) {}
    static void begin(uint16_t, uint16_t) {}
    static bool detect() { return true; }
    static void wakeUp() {}
    static void sleep() {}

    static void display();
    static void display(bool clear);

    static void seekData(uint24_t address);
    static void seekSave(uint24_t address) { seekData(address); }
    static uint8_t readPendingUInt8();
    static uint8_t readPendingLastUInt8();
    static uint16_t readPendingUInt16();
    static uint16_t readPendingLastUInt16();
    static uint24_t readPendingUInt24();
    static uint24_t readPendingLastUInt24();
    static uint32_t readPendingUInt32();
    static uint32_t readPendingLastUInt32();
    static void readBytes(uint8_t *buffer, size_t length);
    static void readBytesEnd(uint8_t *buffer, size_t length);
    static uint8_t readEnd();

    static void readDataBytes(uint24_t address, uint8_t *buffer, size_t length);
    template <typename Type>
    static void readDataObject(uint24_t address, Type &object)
    {
        readDataBytes(address, (uint8_t *)&object, sizeof(object));
    }
    template <typename Type>
    static void readObject(Type &object)
    {
        readBytes((uint8_t *)&object, sizeof(object));
    }

    static void drawBitmap(int16_t x, int16_t y, uint24_t address, uint8_t frame, uint8_t mode);

    static uint8_t loadGameState(uint8_t *gameState, size_t size);
    static void saveGameState(const uint8_t *gameState, size_t size);
    template <typename Type>
    static uint8_t loadGameState(Type &object)
    {
        return loadGameState((uint8_t *)&object, sizeof(object));
    }
    template <typename Type>
    static void saveGameState(const Type &object)
    {
        saveGameState((const uint8_t *)&object, sizeof(object));
    }
};
