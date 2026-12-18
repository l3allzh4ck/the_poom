/*
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * The Arduboy2 API that Jay's games use, for the POOM. The drawing code in
 * core/ab_core.cpp is the portable C++ of the Arduboy2 library by Scott Allen
 * and the Arduboy authors (BSD 3-clause, see THIRD_PARTY.md); the screen,
 * buttons, sound and saves go through jh_hw.h to the POOM.
 */
#pragma once

#include "Arduino.h"
#include "EEPROM.h"

#define WIDTH 128
#define HEIGHT 64

#define BLACK 0
#define WHITE 1
#define CLEAR_BUFFER true
#define INVERT 2

#define UP_BUTTON 128
#define RIGHT_BUTTON 64
#define LEFT_BUTTON 32
#define DOWN_BUTTON 16
#define A_BUTTON 8
#define B_BUTTON 4

/* The POOM has no RGB LED next to the screen: these do nothing. */
#define RED_LED 10
#define GREEN_LED 11
#define BLUE_LED 9
#define RGB_ON LOW
#define RGB_OFF HIGH

#define PIN_SPEAKER_1 5
#define PIN_SPEAKER_2 13

#define EEPROM_VERSION 0
#define EEPROM_SYS_FLAGS 1
#define EEPROM_AUDIO_ON_OFF 2
#define EEPROM_UNIT_ID 8
#define EEPROM_UNIT_NAME 10
#define EEPROM_STORAGE_SPACE_START 16

#define ARDUBOY_LIB_VER 60000

struct Rect
{
    int16_t x;
    int16_t y;
    uint8_t width;
    uint8_t height;
    Rect() = default;
    constexpr Rect(int16_t x, int16_t y, uint8_t width, uint8_t height) : x(x), y(y), width(width), height(height) {}
};

struct Point
{
    int16_t x;
    int16_t y;
    Point() = default;
    constexpr Point(int16_t x, int16_t y) : x(x), y(y) {}
};

class Arduboy2Audio
{
public:
    static void begin();
    static void on();
    static void off();
    static void toggle();
    static void saveOnOff();
    static bool enabled();

protected:
    static bool audio_enabled;
};

class Arduboy2Base
{
public:
    static Arduboy2Audio audio;

    static void begin();
    static void boot();
    static void flashlight();
    static void systemButtons();
    static void bootLogo() {}
    static void waitNoButtons();

    static void setFrameRate(uint8_t rate);
    static void setFrameDuration(uint8_t duration);
    static bool nextFrame();
    static bool nextFrameDEV() { return nextFrame(); }
    static bool everyXFrames(uint8_t frames);
    static int cpuLoad();

    static void display();
    static void display(bool clear);
    static void paintScreen(const uint8_t *image, bool clear = false);
    static void clear();
    static uint8_t *getBuffer();
    static void invert(bool inverse);
    static void allPixelsOn(bool on);
    static void flipVertical(bool) {}
    static void flipHorizontal(bool) {}
    static void setRGBled(uint8_t, uint8_t, uint8_t) {}
    static void setRGBled(uint8_t, uint8_t) {}
    static void freeRGBled() {}
    static void digitalWriteRGB(uint8_t, uint8_t, uint8_t) {}
    static void digitalWriteRGB(uint8_t, uint8_t) {}
    static void idle();
    static void delayShort(uint16_t ms);

    static void drawPixel(int16_t x, int16_t y, uint8_t color = WHITE);
    static uint8_t getPixel(uint8_t x, uint8_t y);
    static void drawCircle(int16_t x0, int16_t y0, uint8_t r, uint8_t color = WHITE);
    static void drawCircleHelper(int16_t x0, int16_t y0, uint8_t r, uint8_t corners, uint8_t color = WHITE);
    static void fillCircle(int16_t x0, int16_t y0, uint8_t r, uint8_t color = WHITE);
    static void fillCircleHelper(int16_t x0, int16_t y0, uint8_t r, uint8_t sides, int16_t delta,
                                 uint8_t color = WHITE);
    static void drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t color = WHITE);
    static void drawRect(int16_t x, int16_t y, uint8_t w, uint8_t h, uint8_t color = WHITE);
    static void drawFastVLine(int16_t x, int16_t y, uint8_t h, uint8_t color = WHITE);
    static void drawFastHLine(int16_t x, int16_t y, uint8_t w, uint8_t color = WHITE);
    static void fillRect(int16_t x, int16_t y, uint8_t w, uint8_t h, uint8_t color = WHITE);
    static void fillScreen(uint8_t color = WHITE);
    static void drawRoundRect(int16_t x, int16_t y, uint8_t w, uint8_t h, uint8_t r, uint8_t color = WHITE);
    static void fillRoundRect(int16_t x, int16_t y, uint8_t w, uint8_t h, uint8_t r, uint8_t color = WHITE);
    static void drawTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2,
                             uint8_t color = WHITE);
    static void fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2,
                             uint8_t color = WHITE);
    static void drawBitmap(int16_t x, int16_t y, const uint8_t *bitmap, uint8_t w, uint8_t h,
                           uint8_t color = WHITE);

    static uint8_t buttonsState();
    static bool pressed(uint8_t buttons);
    static bool anyPressed(uint8_t buttons);
    static bool notPressed(uint8_t buttons);
    static void pollButtons();
    static bool justPressed(uint8_t button);
    static bool justReleased(uint8_t button);

    static bool collide(Point point, Rect rect);
    static bool collide(Rect rect1, Rect rect2);

    static unsigned long generateRandomSeed();
    static void initRandomSeed();
    static void swapInt16(int16_t &a, int16_t &b);

    static uint8_t sBuffer[(HEIGHT * WIDTH) / 8];
    static uint16_t frameCount;
    static uint8_t currentButtonState;
    static uint8_t previousButtonState;

protected:
    static uint8_t eachFrameMillis;
    static uint8_t thisFrameStart;
    static uint8_t lastFrameDurationMs;
    static bool justRendered;
};

/* None of Jay's games print text through Arduboy2; this is here so a game
 * that names the class still builds. */
class Arduboy2 : public Arduboy2Base
{
};

#include "Sprites.h"
