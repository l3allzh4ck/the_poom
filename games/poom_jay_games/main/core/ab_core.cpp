/*
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Arduboy2 for the POOM.
 *
 * The drawing, button and frame code below is the portable C++ of the
 * Arduboy2 library (Copyright (c) 2016-2021, Scott Allen; forked from the
 * Arduboy library, Copyright (c) 2016, Kevin "Arduboy" Bates, Chris Martinez,
 * Josh Goebel, Scott Allen; partly based on Adafruit_SSD1306 and Adafruit-GFX,
 * Copyright (c) 2012, Adafruit Industries). BSD 3-clause licence: see
 * THIRD_PARTY.md. Sprites follow the library's portable SpritesB code.
 *
 * What is different on the POOM: the screen, buttons, clock and saves go
 * through jh_hw.h; the boot logo is skipped; the POOM has no RGB LED; the
 * flashlight (UP held at start) lights the screen while UP stays held, then
 * the game starts, instead of stopping the Arduboy until it is reset.
 */

#include "Arduboy2.h"

#include <string.h>

/* ---- EEPROM: 1 KB copy in RAM, kept in NVS ------------------------------ */

static uint8_t s_ee[JH_EEPROM_BYTES];
static bool s_ee_loaded;
static bool s_ee_dirty;
static uint32_t s_ee_dirty_ms;

#define EE_SAVE_AFTER_MS (300U)

static void ee_load_once_(void)
{
    if (!s_ee_loaded)
    {
        jh_eeprom_load(s_ee, sizeof(s_ee));
        s_ee_loaded = true;
    }
}

extern "C" uint8_t jay_ee_read(size_t addr)
{
    ee_load_once_();
    return s_ee[addr % JH_EEPROM_BYTES];
}

extern "C" void jay_ee_write(size_t addr, uint8_t value)
{
    ee_load_once_();
    uint8_t *p = &s_ee[addr % JH_EEPROM_BYTES];
    if (*p != value)
    {
        *p = value;
        s_ee_dirty = true;
        s_ee_dirty_ms = jh_millis();
    }
}

static void ee_flush_(bool now)
{
    if (s_ee_dirty && (now || ((uint32_t)(jh_millis() - s_ee_dirty_ms) >= EE_SAVE_AFTER_MS)))
    {
        jh_eeprom_save(s_ee, sizeof(s_ee));
        s_ee_dirty = false;
    }
}

extern "C" void jay_before_exit(void)
{
    ee_flush_(true);
}

/* ---- random(): AVR libc's generator ------------------------------------- */
/* Park-Miller "minimal standard" generator, as AVR libc's random() (the
 * algorithm from the AVR libc and BSD sources: x = 16807 * x mod 2^31-1,
 * computed with Schrage's method, seed 0 replaced by 123459876). */

static uint32_t s_rand_next = 1;

long jay_avr_random(void)
{
    int32_t hi, lo, x;
    x = (int32_t)s_rand_next;
    if (x == 0)
    {
        x = 123459876L;
    }
    hi = x / 127773L;
    lo = x % 127773L;
    x = 16807L * lo - 2836L * hi;
    if (x < 0)
    {
        x += 0x7fffffffL;
    }
    s_rand_next = (uint32_t)x;
    return (long)((uint32_t)x % ((uint32_t)0x7fffffffUL + 1U));
}

void jay_avr_srandom(unsigned long seed)
{
    s_rand_next = (uint32_t)seed;
}

/* ---- Number to text ------------------------------------------------------ */

extern "C" char *jay_ultoa(unsigned long value, char *buf, int radix)
{
    char tmp[34];
    int n = 0;
    if ((radix < 2) || (radix > 36))
    {
        buf[0] = '\0';
        return buf;
    }
    do
    {
        const unsigned d = (unsigned)(value % (unsigned long)radix);
        tmp[n++] = (char)((d < 10U) ? ('0' + d) : ('a' + d - 10U));
        value /= (unsigned long)radix;
    } while ((value != 0UL) && (n < (int)sizeof(tmp)));
    for (int i = 0; i < n; i++)
    {
        buf[i] = tmp[n - 1 - i];
    }
    buf[n] = '\0';
    return buf;
}

extern "C" char *jay_ltoa(long value, char *buf, int radix)
{
    if ((radix == 10) && (value < 0))
    {
        buf[0] = '-';
        jay_ultoa((unsigned long)(-(value + 1)) + 1UL, buf + 1, radix);
        return buf;
    }
    return jay_ultoa((unsigned long)value, buf, radix);
}

/* ---- Audio on/off (kept at EEPROM address 2, as on the Arduboy) ---------- */

bool Arduboy2Audio::audio_enabled = false;

void Arduboy2Audio::on() { audio_enabled = true; }
void Arduboy2Audio::off() { audio_enabled = false; }
void Arduboy2Audio::toggle() { audio_enabled = !audio_enabled; }
void Arduboy2Audio::saveOnOff() { jay_ee_write(EEPROM_AUDIO_ON_OFF, audio_enabled ? 1U : 0U); }
bool Arduboy2Audio::enabled() { return audio_enabled; }
void Arduboy2Audio::begin()
{
    if (jay_ee_read(EEPROM_AUDIO_ON_OFF) != 0U)
    {
        on();
    }
    else
    {
        off();
    }
}

/* ---- Arduboy2Base state -------------------------------------------------- */

Arduboy2Audio Arduboy2Base::audio;
uint8_t Arduboy2Base::sBuffer[(HEIGHT * WIDTH) / 8];
uint16_t Arduboy2Base::frameCount = 0;
uint8_t Arduboy2Base::currentButtonState = 0;
uint8_t Arduboy2Base::previousButtonState = 0;
uint8_t Arduboy2Base::eachFrameMillis = 16;
uint8_t Arduboy2Base::thisFrameStart;
uint8_t Arduboy2Base::lastFrameDurationMs;
bool Arduboy2Base::justRendered = false;

static uint32_t s_last_idle_ms;

void Arduboy2Base::idle()
{
    jh_idle();
    s_last_idle_ms = jh_millis();
}

void Arduboy2Base::delayShort(uint16_t ms)
{
    jh_delay_ms(ms);
    s_last_idle_ms = jh_millis();
}

void Arduboy2Base::begin()
{
    boot();
    clear();
    display();
    flashlight();
    systemButtons();
    audio.begin();
    waitNoButtons();
}

void Arduboy2Base::boot()
{
    ee_load_once_();
}

void Arduboy2Base::flashlight()
{
    if (!pressed(UP_BUTTON))
    {
        return;
    }
    fillScreen(WHITE);
    display();
    while (pressed(UP_BUTTON))
    {
        delayShort(10);
    }
    clear();
    display();
}

void Arduboy2Base::systemButtons()
{
    while (pressed(B_BUTTON))
    {
        if (pressed(UP_BUTTON))
        {
            audio.on();
            audio.saveOnOff();
        }
        else if (pressed(DOWN_BUTTON))
        {
            audio.off();
            audio.saveOnOff();
        }
        delayShort(10);
    }
}

void Arduboy2Base::waitNoButtons()
{
    do
    {
        delayShort(50);
    } while (buttonsState());
}

/* Frame management */

void Arduboy2Base::setFrameRate(uint8_t rate)
{
    eachFrameMillis = (uint8_t)(1000 / ((rate == 0U) ? 1U : rate));
}

void Arduboy2Base::setFrameDuration(uint8_t duration)
{
    eachFrameMillis = duration;
}

bool Arduboy2Base::everyXFrames(uint8_t frames)
{
    return (frames == 0U) ? false : ((frameCount % frames) == 0);
}

bool Arduboy2Base::nextFrame()
{
    uint8_t now = (uint8_t)millis();
    uint8_t frameDurationMs = now - thisFrameStart;

    ee_flush_(false);
    (void)jh_buttons(); /* keeps watching the exit combo */

    if (justRendered)
    {
        lastFrameDurationMs = frameDurationMs;
        justRendered = false;
        return false;
    }
    else if (frameDurationMs < eachFrameMillis)
    {
        if (++frameDurationMs < eachFrameMillis)
        {
            idle();
        }
        return false;
    }

    /* A game that is always behind never idles; let the rest of the POOM run
     * now and then anyway. */
    if ((uint32_t)(jh_millis() - s_last_idle_ms) > 100U)
    {
        idle();
    }

    justRendered = true;
    thisFrameStart = now;
    frameCount++;
    return true;
}

int Arduboy2Base::cpuLoad()
{
    return (eachFrameMillis == 0U) ? 0 : (lastFrameDurationMs * 100 / eachFrameMillis);
}

unsigned long Arduboy2Base::generateRandomSeed()
{
    return (unsigned long)jh_random_seed();
}

void Arduboy2Base::initRandomSeed()
{
    randomSeed(generateRandomSeed());
}

/* Graphics */

void Arduboy2Base::clear()
{
    fillScreen(BLACK);
}

void Arduboy2Base::drawPixel(int16_t x, int16_t y, uint8_t color)
{
    if (x < 0 || x > (WIDTH - 1) || y < 0 || y > (HEIGHT - 1))
    {
        return;
    }

    uint16_t row_offset;
    uint8_t bit;

    bit = 1 << (y & 7);
    row_offset = (y & 0xF8) * WIDTH / 8 + x;
    uint8_t data = sBuffer[row_offset] | bit;
    if (!(color & _BV(0)))
        data ^= bit;
    sBuffer[row_offset] = data;
}

uint8_t Arduboy2Base::getPixel(uint8_t x, uint8_t y)
{
    if ((x >= WIDTH) || (y >= HEIGHT))
    {
        return BLACK;
    }
    uint8_t row = y / 8;
    uint8_t bit_position = y % 8;
    return (sBuffer[(row * WIDTH) + x] & _BV(bit_position)) >> bit_position;
}

void Arduboy2Base::drawCircle(int16_t x0, int16_t y0, uint8_t r, uint8_t color)
{
    int16_t f = 1 - r;
    int16_t ddF_x = 1;
    int16_t ddF_y = -2 * r;
    int16_t x = 0;
    int16_t y = r;

    drawPixel(x0, y0 + r, color);
    drawPixel(x0, y0 - r, color);
    drawPixel(x0 + r, y0, color);
    drawPixel(x0 - r, y0, color);

    while (x < y)
    {
        if (f >= 0)
        {
            y--;
            ddF_y += 2;
            f += ddF_y;
        }

        x++;
        ddF_x += 2;
        f += ddF_x;

        drawPixel(x0 + x, y0 + y, color);
        drawPixel(x0 - x, y0 + y, color);
        drawPixel(x0 + x, y0 - y, color);
        drawPixel(x0 - x, y0 - y, color);
        drawPixel(x0 + y, y0 + x, color);
        drawPixel(x0 - y, y0 + x, color);
        drawPixel(x0 + y, y0 - x, color);
        drawPixel(x0 - y, y0 - x, color);
    }
}

void Arduboy2Base::drawCircleHelper(int16_t x0, int16_t y0, uint8_t r, uint8_t corners, uint8_t color)
{
    int16_t f = 1 - r;
    int16_t ddF_x = 1;
    int16_t ddF_y = -2 * r;
    int16_t x = 0;
    int16_t y = r;

    while (x < y)
    {
        if (f >= 0)
        {
            y--;
            ddF_y += 2;
            f += ddF_y;
        }

        x++;
        ddF_x += 2;
        f += ddF_x;

        if (corners & 0x4) // lower right
        {
            drawPixel(x0 + x, y0 + y, color);
            drawPixel(x0 + y, y0 + x, color);
        }
        if (corners & 0x2) // upper right
        {
            drawPixel(x0 + x, y0 - y, color);
            drawPixel(x0 + y, y0 - x, color);
        }
        if (corners & 0x8) // lower left
        {
            drawPixel(x0 - y, y0 + x, color);
            drawPixel(x0 - x, y0 + y, color);
        }
        if (corners & 0x1) // upper left
        {
            drawPixel(x0 - y, y0 - x, color);
            drawPixel(x0 - x, y0 - y, color);
        }
    }
}

void Arduboy2Base::fillCircle(int16_t x0, int16_t y0, uint8_t r, uint8_t color)
{
    drawFastVLine(x0, y0 - r, 2 * r + 1, color);
    fillCircleHelper(x0, y0, r, 3, 0, color);
}

void Arduboy2Base::fillCircleHelper(int16_t x0, int16_t y0, uint8_t r, uint8_t sides, int16_t delta, uint8_t color)
{
    int16_t f = 1 - r;
    int16_t ddF_x = 1;
    int16_t ddF_y = -2 * r;
    int16_t x = 0;
    int16_t y = r;

    while (x < y)
    {
        if (f >= 0)
        {
            y--;
            ddF_y += 2;
            f += ddF_y;
        }

        x++;
        ddF_x += 2;
        f += ddF_x;

        if (sides & 0x1) // right side
        {
            drawFastVLine(x0 + x, y0 - y, 2 * y + 1 + delta, color);
            drawFastVLine(x0 + y, y0 - x, 2 * x + 1 + delta, color);
        }

        if (sides & 0x2) // left side
        {
            drawFastVLine(x0 - x, y0 - y, 2 * y + 1 + delta, color);
            drawFastVLine(x0 - y, y0 - x, 2 * x + 1 + delta, color);
        }
    }
}

void Arduboy2Base::drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t color)
{
    // bresenham's algorithm - thx wikpedia
    bool steep = abs(y1 - y0) > abs(x1 - x0);
    if (steep)
    {
        swapInt16(x0, y0);
        swapInt16(x1, y1);
    }

    if (x0 > x1)
    {
        swapInt16(x0, x1);
        swapInt16(y0, y1);
    }

    int16_t dx, dy;
    dx = x1 - x0;
    dy = abs(y1 - y0);

    int16_t err = dx / 2;
    int8_t ystep;

    if (y0 < y1)
    {
        ystep = 1;
    }
    else
    {
        ystep = -1;
    }

    for (; x0 <= x1; x0++)
    {
        if (steep)
        {
            drawPixel(y0, x0, color);
        }
        else
        {
            drawPixel(x0, y0, color);
        }

        err -= dy;
        if (err < 0)
        {
            y0 += ystep;
            err += dx;
        }
    }
}

void Arduboy2Base::drawRect(int16_t x, int16_t y, uint8_t w, uint8_t h, uint8_t color)
{
    drawFastHLine(x, y, w, color);
    drawFastHLine(x, y + h - 1, w, color);
    drawFastVLine(x, y, h, color);
    drawFastVLine(x + w - 1, y, h, color);
}

void Arduboy2Base::drawFastVLine(int16_t x, int16_t y, uint8_t h, uint8_t color)
{
    int end = y + h;
    for (int a = max(0, (int)y); a < min(end, HEIGHT); a++)
    {
        drawPixel(x, a, color);
    }
}

void Arduboy2Base::drawFastHLine(int16_t x, int16_t y, uint8_t w, uint8_t color)
{
    int16_t xEnd; // last x point + 1

    // Do y bounds checks
    if (y < 0 || y >= HEIGHT)
        return;

    xEnd = x + w;

    // Check if the entire line is not on the display
    if (xEnd <= 0 || x >= WIDTH)
        return;

    // Don't start before the left edge
    if (x < 0)
        x = 0;

    // Don't end past the right edge
    if (xEnd > WIDTH)
        xEnd = WIDTH;

    // calculate actual width (even if unchanged)
    w = xEnd - x;

    // buffer pointer plus row offset + x offset
    uint8_t *pBuf = sBuffer + ((y / 8) * WIDTH) + x;

    // pixel mask
    uint8_t mask = 1 << (y & 7);

    switch (color)
    {
    case WHITE:
        while (w--)
        {
            *pBuf++ |= mask;
        }
        break;

    case BLACK:
        mask = ~mask;
        while (w--)
        {
            *pBuf++ &= mask;
        }
        break;
    }
}

void Arduboy2Base::fillRect(int16_t x, int16_t y, uint8_t w, uint8_t h, uint8_t color)
{
    // stupidest version - update in subclasses if desired!
    for (int16_t i = x; i < x + w; i++)
    {
        drawFastVLine(i, y, h, color);
    }
}

void Arduboy2Base::fillScreen(uint8_t color)
{
    memset(sBuffer, (color != BLACK) ? 0xFF : 0x00, sizeof(sBuffer));
}

void Arduboy2Base::drawRoundRect(int16_t x, int16_t y, uint8_t w, uint8_t h, uint8_t r, uint8_t color)
{
    // smarter version
    drawFastHLine(x + r, y, w - 2 * r, color);         // Top
    drawFastHLine(x + r, y + h - 1, w - 2 * r, color); // Bottom
    drawFastVLine(x, y + r, h - 2 * r, color);         // Left
    drawFastVLine(x + w - 1, y + r, h - 2 * r, color); // Right
    // draw four corners
    drawCircleHelper(x + r, y + r, r, 1, color);
    drawCircleHelper(x + w - r - 1, y + r, r, 2, color);
    drawCircleHelper(x + w - r - 1, y + h - r - 1, r, 4, color);
    drawCircleHelper(x + r, y + h - r - 1, r, 8, color);
}

void Arduboy2Base::fillRoundRect(int16_t x, int16_t y, uint8_t w, uint8_t h, uint8_t r, uint8_t color)
{
    // smarter version
    fillRect(x + r, y, w - 2 * r, h, color);

    // draw four corners
    fillCircleHelper(x + w - r - 1, y + r, r, 1, h - 2 * r - 1, color);
    fillCircleHelper(x + r, y + r, r, 2, h - 2 * r - 1, color);
}

void Arduboy2Base::drawTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2,
                                uint8_t color)
{
    drawLine(x0, y0, x1, y1, color);
    drawLine(x1, y1, x2, y2, color);
    drawLine(x2, y2, x0, y0, color);
}

void Arduboy2Base::fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2,
                                uint8_t color)
{
    int16_t a, b, y, last;
    // Sort coordinates by Y order (y2 >= y1 >= y0)
    if (y0 > y1)
    {
        swapInt16(y0, y1);
        swapInt16(x0, x1);
    }
    if (y1 > y2)
    {
        swapInt16(y2, y1);
        swapInt16(x2, x1);
    }
    if (y0 > y1)
    {
        swapInt16(y0, y1);
        swapInt16(x0, x1);
    }

    if (y0 == y2)
    { // Handle awkward all-on-same-line case as its own thing
        a = b = x0;
        if (x1 < a)
        {
            a = x1;
        }
        else if (x1 > b)
        {
            b = x1;
        }
        if (x2 < a)
        {
            a = x2;
        }
        else if (x2 > b)
        {
            b = x2;
        }
        drawFastHLine(a, y0, b - a + 1, color);
        return;
    }

    int16_t dx01 = x1 - x0, dy01 = y1 - y0, dx02 = x2 - x0, dy02 = y2 - y0, dx12 = x2 - x1, dy12 = y2 - y1,
            sa = 0, sb = 0;

    // For upper part of triangle, find scanline crossings for segments
    // 0-1 and 0-2.  If y1=y2 (flat-bottomed triangle), the scanline y1
    // is included here (and second loop will be skipped, avoiding a /0
    // error there), otherwise scanline y1 is skipped here and handled
    // in the second loop...which also avoids a /0 error here if y0=y1
    // (flat-topped triangle).
    if (y1 == y2)
    {
        last = y1; // Include y1 scanline
    }
    else
    {
        last = y1 - 1; // Skip it
    }

    for (y = y0; y <= last; y++)
    {
        a = x0 + sa / dy01;
        b = x0 + sb / dy02;
        sa += dx01;
        sb += dx02;

        if (a > b)
        {
            swapInt16(a, b);
        }

        drawFastHLine(a, y, b - a + 1, color);
    }

    // For lower part of triangle, find scanline crossings for segments
    // 0-2 and 1-2.  This loop is skipped if y1=y2.
    sa = dx12 * (y - y1);
    sb = dx02 * (y - y0);

    for (; y <= y2; y++)
    {
        a = x1 + sa / dy12;
        b = x0 + sb / dy02;
        sa += dx12;
        sb += dx02;

        if (a > b)
        {
            swapInt16(a, b);
        }

        drawFastHLine(a, y, b - a + 1, color);
    }
}

void Arduboy2Base::drawBitmap(int16_t x, int16_t y, const uint8_t *bitmap, uint8_t w, uint8_t h, uint8_t color)
{
    // no need to draw at all if we're offscreen
    if (x + w <= 0 || x > WIDTH - 1 || y + h <= 0 || y > HEIGHT - 1)
        return;

    int yOffset = abs(y) % 8;
    int sRow = y / 8;
    if (y < 0)
    {
        sRow--;
        yOffset = 8 - yOffset;
    }
    int rows = h / 8;
    if (h % 8 != 0)
        rows++;
    for (int a = 0; a < rows; a++)
    {
        int bRow = sRow + a;
        if (bRow > (HEIGHT / 8) - 1)
            break;
        if (bRow > -2)
        {
            for (int iCol = 0; iCol < w; iCol++)
            {
                if (iCol + x > (WIDTH - 1))
                    break;
                if (iCol + x >= 0)
                {
                    if (bRow >= 0)
                    {
                        if (color == WHITE)
                            sBuffer[(bRow * WIDTH) + x + iCol] |= pgm_read_byte(bitmap + (a * w) + iCol) << yOffset;
                        else if (color == BLACK)
                            sBuffer[(bRow * WIDTH) + x + iCol] &= ~(pgm_read_byte(bitmap + (a * w) + iCol) << yOffset);
                        else
                            sBuffer[(bRow * WIDTH) + x + iCol] ^= pgm_read_byte(bitmap + (a * w) + iCol) << yOffset;
                    }
                    if (yOffset && bRow < (HEIGHT / 8) - 1 && bRow > -2)
                    {
                        if (color == WHITE)
                            sBuffer[((bRow + 1) * WIDTH) + x + iCol] |=
                                pgm_read_byte(bitmap + (a * w) + iCol) >> (8 - yOffset);
                        else if (color == BLACK)
                            sBuffer[((bRow + 1) * WIDTH) + x + iCol] &=
                                ~(pgm_read_byte(bitmap + (a * w) + iCol) >> (8 - yOffset));
                        else
                            sBuffer[((bRow + 1) * WIDTH) + x + iCol] ^=
                                pgm_read_byte(bitmap + (a * w) + iCol) >> (8 - yOffset);
                    }
                }
            }
        }
    }
}

void Arduboy2Base::display()
{
    jh_display(sBuffer);
}

void Arduboy2Base::display(bool clear)
{
    jh_display(sBuffer);
    if (clear)
    {
        fillScreen(BLACK);
    }
}

void Arduboy2Base::paintScreen(const uint8_t *image, bool clear)
{
    jh_display(image);
    if (clear && (image == sBuffer))
    {
        fillScreen(BLACK);
    }
}

uint8_t *Arduboy2Base::getBuffer()
{
    return sBuffer;
}

void Arduboy2Base::invert(bool inverse)
{
    jh_invert(inverse);
}

void Arduboy2Base::allPixelsOn(bool on)
{
    (void)on;
}

uint8_t Arduboy2Base::buttonsState()
{
    return jh_buttons();
}

bool Arduboy2Base::pressed(uint8_t buttons)
{
    return (buttonsState() & buttons) == buttons;
}

bool Arduboy2Base::anyPressed(uint8_t buttons)
{
    return (buttonsState() & buttons) != 0;
}

bool Arduboy2Base::notPressed(uint8_t buttons)
{
    return (buttonsState() & buttons) == 0;
}

void Arduboy2Base::pollButtons()
{
    previousButtonState = currentButtonState;
    currentButtonState = buttonsState();
}

bool Arduboy2Base::justPressed(uint8_t button)
{
    return (!(previousButtonState & button) && (currentButtonState & button));
}

bool Arduboy2Base::justReleased(uint8_t button)
{
    return ((previousButtonState & button) && !(currentButtonState & button));
}

bool Arduboy2Base::collide(Point point, Rect rect)
{
    return ((point.x >= rect.x) && (point.x < rect.x + rect.width) && (point.y >= rect.y) &&
            (point.y < rect.y + rect.height));
}

bool Arduboy2Base::collide(Rect rect1, Rect rect2)
{
    return !(rect2.x >= rect1.x + rect1.width || rect2.x + rect2.width <= rect1.x ||
             rect2.y >= rect1.y + rect1.height || rect2.y + rect2.height <= rect1.y);
}

void Arduboy2Base::swapInt16(int16_t &a, int16_t &b)
{
    int16_t temp = a;
    a = b;
    b = temp;
}

/* ---- Sprites (portable SpritesB code) ----------------------------------- */

void Sprites::drawExternalMask(int16_t x, int16_t y, const uint8_t *bitmap, const uint8_t *mask, uint8_t frame,
                               uint8_t mask_frame)
{
    draw(x, y, bitmap, frame, mask, mask_frame, SPRITE_MASKED);
}

void Sprites::drawOverwrite(int16_t x, int16_t y, const uint8_t *bitmap, uint8_t frame)
{
    draw(x, y, bitmap, frame, NULL, 0, SPRITE_OVERWRITE);
}

void Sprites::drawErase(int16_t x, int16_t y, const uint8_t *bitmap, uint8_t frame)
{
    draw(x, y, bitmap, frame, NULL, 0, SPRITE_IS_MASK_ERASE);
}

void Sprites::drawSelfMasked(int16_t x, int16_t y, const uint8_t *bitmap, uint8_t frame)
{
    draw(x, y, bitmap, frame, NULL, 0, SPRITE_IS_MASK);
}

void Sprites::drawPlusMask(int16_t x, int16_t y, const uint8_t *bitmap, uint8_t frame)
{
    draw(x, y, bitmap, frame, NULL, 0, SPRITE_PLUS_MASK);
}

void Sprites::draw(int16_t x, int16_t y, const uint8_t *bitmap, uint8_t frame, const uint8_t *mask,
                   uint8_t sprite_frame, uint8_t drawMode)
{
    unsigned int frame_offset;

    if (bitmap == NULL)
        return;

    uint8_t width = pgm_read_byte(bitmap);
    uint8_t height = pgm_read_byte(++bitmap);
    bitmap++;
    if (frame > 0 || sprite_frame > 0)
    {
        frame_offset = (width * (height / 8 + (height % 8 == 0 ? 0 : 1)));
        // sprite plus mask uses twice as much space for each frame
        if (drawMode == SPRITE_PLUS_MASK)
        {
            frame_offset *= 2;
        }
        else if (mask != NULL)
        {
            mask += sprite_frame * frame_offset;
        }
        bitmap += frame * frame_offset;
    }

    // if we're detecting the draw mode then base it on whether a mask
    // was passed as a separate object
    if (drawMode == SPRITE_AUTO_MODE)
    {
        drawMode = mask == NULL ? SPRITE_UNMASKED : SPRITE_MASKED;
    }

    drawBitmap(x, y, bitmap, mask, width, height, drawMode);
}

void Sprites::drawBitmap(int16_t x, int16_t y, const uint8_t *bitmap, const uint8_t *mask, uint8_t w, uint8_t h,
                         uint8_t draw_mode)
{
    // no need to draw at all of we're offscreen
    if (x + w <= 0 || x > WIDTH - 1 || y + h <= 0 || y > HEIGHT - 1)
        return;

    if (bitmap == NULL)
        return;

    // xOffset technically doesn't need to be 16 bit but the math operations
    // are measurably faster if it is
    uint16_t xOffset, ofs;
    int8_t yOffset = y & 7;
    int8_t sRow = y / 8;
    uint8_t loop_h, start_h, rendered_width;

    if (y < 0 && yOffset > 0)
    {
        sRow--;
    }

    // if the left side of the render is offscreen skip those loops
    if (x < 0)
    {
        xOffset = abs(x);
    }
    else
    {
        xOffset = 0;
    }

    // if the right side of the render is offscreen skip those loops
    if (x + w > WIDTH - 1)
    {
        rendered_width = ((WIDTH - x) - xOffset);
    }
    else
    {
        rendered_width = (w - xOffset);
    }

    // if the top side of the render is offscreen skip those loops
    if (sRow < -1)
    {
        start_h = abs(sRow) - 1;
    }
    else
    {
        start_h = 0;
    }

    loop_h = h / 8 + (h % 8 > 0 ? 1 : 0); // divide, then round up

    // if (sRow + loop_h - 1 > (HEIGHT/8)-1)
    if (sRow + loop_h > (HEIGHT / 8))
    {
        loop_h = (HEIGHT / 8) - sRow;
    }

    // prepare variables for loops later so we can compare with 0
    // instead of comparing two variables
    loop_h -= start_h;

    sRow += start_h;
    ofs = (sRow * WIDTH) + x + xOffset;

    uint8_t mul_amt = 1 << yOffset;
    uint16_t mask_data;
    uint16_t bitmap_data;

    const uint8_t ofs_step = draw_mode == SPRITE_PLUS_MASK ? 2 : 1;
    const uint8_t ofs_stride = (w - rendered_width) * ofs_step;
    const uint16_t initial_bofs = ((start_h * w) + xOffset) * ofs_step;

    const uint8_t *bofs = bitmap + initial_bofs;
    const uint8_t *mask_ofs = !mask ? bitmap : mask;
    mask_ofs += initial_bofs + ofs_step - 1;

    for (uint8_t a = 0; a < loop_h; a++)
    {
        for (uint8_t iCol = 0; iCol < rendered_width; iCol++)
        {
            uint8_t data;

            bitmap_data = pgm_read_byte(bofs) * mul_amt;
            mask_data = ~bitmap_data;

            if (draw_mode == SPRITE_UNMASKED)
            {
                mask_data = ~(0xFF * mul_amt);
            }
            else if (draw_mode == SPRITE_IS_MASK_ERASE)
            {
                bitmap_data = 0;
            }
            else
            {
                mask_data = ~(pgm_read_byte(mask_ofs) * mul_amt);
            }

            if (sRow >= 0)
            {
                data = Arduboy2Base::sBuffer[ofs];
                data &= (uint8_t)(mask_data);
                data |= (uint8_t)(bitmap_data);
                Arduboy2Base::sBuffer[ofs] = data;
            }
            if (yOffset != 0 && sRow < 7)
            {
                const size_t index = static_cast<uint16_t>(ofs + WIDTH);
                data = Arduboy2Base::sBuffer[index];
                data &= (uint8_t)(mask_data >> 8);
                data |= (uint8_t)(bitmap_data >> 8);
                Arduboy2Base::sBuffer[index] = data;
            }
            ofs++;
            mask_ofs += ofs_step;
            bofs += ofs_step;
        }
        sRow++;
        bofs += ofs_stride;
        mask_ofs += ofs_stride;
        ofs += WIDTH - rendered_width;
    }
}
