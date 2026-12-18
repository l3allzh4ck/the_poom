/*
 * SPDX-License-Identifier: CC0-1.0
 *
 * ArduboyFX for the POOM. The game's fxdata file is built into the .bin
 * (EMBED_FILES in main/CMakeLists.txt) and read straight from flash.
 *
 * drawBitmap() is the portable (non-AVR) code of ArduboyFX by Mr.Blinky
 * (CC0, see THIRD_PARTY.md), with two fixes so it matches what the AVR code
 * does on a real Arduboy FX: the two mode tests use the flag bits, not the
 * flag numbers ("mode & dbfWhiteBlack" and "mode & dbfInvert" in the
 * original), so masked bitmaps keep their own mask and the lower half-row
 * blends like the upper one. The screen index of that lower half-row is
 * kept to 16 bits as on the AVR: with a bitmap starting just above the
 * screen the row index is -1 and the sum wraps back onto the top row.
 */

#include "ArduboyFX.h"

#include <string.h>

#include "jay_game_cfg.h"

#if JAY_HAS_FX
extern const uint8_t jay_fx_start[] asm("_binary_jay_fx_bin_start");
extern const uint8_t jay_fx_end[] asm("_binary_jay_fx_bin_end");
#define FX_DATA (jay_fx_start)
#define FX_SIZE ((uint32_t)(jay_fx_end - jay_fx_start))
#else
/* This game has no FX art: every read gives 0xFF. */
static const uint8_t jay_fx_none[1] = {0xFF};
static uint32_t s_fx_size_none = 0U;
#define FX_DATA (jay_fx_none)
#define FX_SIZE (s_fx_size_none)
#endif

/* Reading past the end gives 0xFF, like erased flash. */
static uint32_t s_pos;

static inline uint8_t fx_byte_(uint32_t addr)
{
    return (addr < FX_SIZE) ? FX_DATA[addr] : 0xFFU;
}

void FX::display()
{
    Arduboy2Base::display();
}

void FX::display(bool clear)
{
    Arduboy2Base::display(clear);
}

void FX::seekData(uint24_t address)
{
    s_pos = address;
}

uint8_t FX::readPendingUInt8()
{
    return fx_byte_(s_pos++);
}

uint8_t FX::readPendingLastUInt8()
{
    return readPendingUInt8();
}

uint8_t FX::readEnd()
{
    return readPendingUInt8();
}

uint16_t FX::readPendingUInt16()
{
    const uint16_t hi = readPendingUInt8();
    const uint16_t lo = readPendingUInt8();
    return (uint16_t)((hi << 8) | lo);
}

uint16_t FX::readPendingLastUInt16()
{
    return readPendingUInt16();
}

uint24_t FX::readPendingUInt24()
{
    const uint24_t hi = readPendingUInt16();
    const uint24_t lo = readPendingUInt8();
    return (hi << 8) | lo;
}

uint24_t FX::readPendingLastUInt24()
{
    return readPendingUInt24();
}

uint32_t FX::readPendingUInt32()
{
    const uint32_t hi = readPendingUInt16();
    const uint32_t lo = readPendingUInt16();
    return (hi << 16) | lo;
}

uint32_t FX::readPendingLastUInt32()
{
    return readPendingUInt32();
}

void FX::readBytes(uint8_t *buffer, size_t length)
{
    for (size_t i = 0; i < length; i++)
    {
        buffer[i] = readPendingUInt8();
    }
}

void FX::readBytesEnd(uint8_t *buffer, size_t length)
{
    readBytes(buffer, length);
}

void FX::readDataBytes(uint24_t address, uint8_t *buffer, size_t length)
{
    if (buffer == NULL)
    {
        return;
    }
    if ((address < FX_SIZE) && (length <= (FX_SIZE - address)))
    {
        memcpy(buffer, &FX_DATA[address], length);
    }
    else
    {
        for (size_t i = 0; i < length; i++)
        {
            buffer[i] = fx_byte_(address + (uint32_t)i);
        }
    }
    s_pos = address + (uint32_t)length;
}

/* The save block: kept in NVS. A game state is found when one of the same
 * size was saved, as on the FX chip. */
uint8_t FX::loadGameState(uint8_t *gameState, size_t size)
{
    static uint8_t tmp[4096];
    if ((gameState == NULL) || (size == 0U) || (size > sizeof(tmp)))
    {
        return 0;
    }
    if (jh_fxsave_load(tmp, sizeof(tmp)) != size)
    {
        return 0;
    }
    memcpy(gameState, tmp, size);
    return 1;
}

void FX::saveGameState(const uint8_t *gameState, size_t size)
{
    if ((gameState == NULL) || (size == 0U) || (size > 4094U))
    {
        return;
    }
    jh_fxsave_save(gameState, size);
}

/* Helpers of the portable ArduboyFX code. */
static inline uint8_t bitShiftLeftUInt8(uint8_t bit) { return (uint8_t)(1U << (bit & 7U)); }
static inline uint8_t bitShiftRightMaskUInt8(uint8_t bit) { return (uint8_t)(0xFFU >> (bit & 7U)); }
static inline uint16_t multiplyUInt8(uint8_t a, uint8_t b) { return (uint16_t)((uint16_t)a * b); }
static inline uint8_t fastDiv8(uint8_t i) { return (uint8_t)(i >> 3); }

void FX::drawBitmap(int16_t x, int16_t y, uint24_t address, uint8_t frame, uint8_t mode)
{
    // read bitmap dimensions from flash
    seekData(address);
    int16_t width = readPendingUInt16();
    int16_t height = readPendingLastUInt16();
    // return if the bitmap is completely off screen
    if (x + width <= 0 || x >= WIDTH || y + height <= 0 || y >= HEIGHT)
        return;

    // determine render width
    int16_t skipleft = 0;
    uint8_t renderwidth;
    if (x < 0)
    {
        skipleft = -x;
        if (width - skipleft < WIDTH)
            renderwidth = width - skipleft;
        else
            renderwidth = WIDTH;
    }
    else
    {
        if (x + width > WIDTH)
            renderwidth = WIDTH - x;
        else
            renderwidth = width;
    }

    // determine render height
    int16_t skiptop;     // pixel to be skipped at the top
    int8_t renderheight; // in pixels
    if (y < 0)
    {
        skiptop = -y & -8; // optimized -y / 8 * 8
        if (height - skiptop <= HEIGHT)
            renderheight = height - skiptop;
        else
            renderheight = HEIGHT + (-y & 7);
        skiptop = skiptop >> 3; // pixels to displayrows
    }
    else
    {
        skiptop = 0;
        if (y + height > HEIGHT)
            renderheight = HEIGHT - y;
        else
            renderheight = height;
    }
    uint24_t offset = (uint24_t)(frame * ((uint16_t)(height + (uint16_t)7) >> 3) + skiptop) * width + skipleft;
    if (mode & dbmMasked)
    {
        offset += offset; // double for masked bitmaps
        width += width;
    }
    address += offset + 4; // skip non rendered pixels, width, height
    int8_t displayrow = (y >> 3) + skiptop;
    uint16_t displayoffset = displayrow * WIDTH + x + skipleft;
    if (mode & dbmFlip)
        displayoffset += renderwidth - 1;
    uint8_t yshift = bitShiftLeftUInt8(y); // shift by multiply

    uint8_t lastmask = bitShiftRightMaskUInt8(8 - height); // mask for bottom most pixels
    do
    {
        seekData(address);
        address += width;
        mode &= ~((1 << dbfExtraRow));
        if (yshift != 1 && displayrow < (HEIGHT / 8 - 1))
            mode |= (1 << dbfExtraRow);
        uint8_t rowmask = 0xFF;
        if (renderheight < 8)
            rowmask = lastmask;
        for (uint8_t c = 0; c < renderwidth; c++)
        {
            uint8_t bitmapbyte = readPendingUInt8();
            if (mode & (1 << dbfReverseBlack))
                bitmapbyte ^= rowmask;
            uint8_t maskbyte = rowmask;
            if (mode & (1 << dbfWhiteBlack))
                maskbyte = bitmapbyte;
            if (mode & (1 << dbfBlack))
                bitmapbyte = 0;
            uint16_t bitmap = multiplyUInt8(bitmapbyte, yshift);
            if (mode & (1 << dbfMasked))
            {
                uint8_t tmp = readPendingUInt8();
                if ((mode & (1 << dbfWhiteBlack)) == 0)
                    maskbyte = tmp;
            }
            uint16_t mask = multiplyUInt8(maskbyte, yshift);
            if (displayrow >= 0)
            {
                uint8_t pixels = bitmap;
                uint8_t display = Arduboy2Base::sBuffer[displayoffset];
                if ((mode & (1 << dbfInvert)) == 0)
                    pixels ^= display;
                pixels &= mask;
                pixels ^= display;
                Arduboy2Base::sBuffer[displayoffset] = pixels;
            }
            if (mode & (1 << dbfExtraRow))
            {
                uint8_t display = Arduboy2Base::sBuffer[(uint16_t)(displayoffset + WIDTH)];
                uint8_t pixels = bitmap >> 8;
                if ((mode & (1 << dbfInvert)) == 0)
                    pixels ^= display;
                pixels &= mask >> 8;
                pixels ^= display;
                Arduboy2Base::sBuffer[(uint16_t)(displayoffset + WIDTH)] = pixels;
            }
            (mode & (1 << dbfFlip)) ? displayoffset-- : displayoffset++;
        }
        displayoffset += WIDTH;
        (mode & (1 << dbfFlip)) ? displayoffset += renderwidth : displayoffset -= renderwidth;
        displayrow++;
        renderheight -= 8;
        readEnd();
    } while (renderheight > 0);
}
