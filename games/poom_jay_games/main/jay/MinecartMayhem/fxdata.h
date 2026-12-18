// made by art/make_fx.py: do not edit by hand
#pragma once
#include <ArduboyFX.h>
constexpr uint16_t FX_DATA_PAGE = 0xFF18;
constexpr uint16_t FX_SAVE_PAGE = 0xFFF0;
constexpr uint24_t FX_CART_BACK = 0x000000, FX_CART_FRONT = 0x006304;   // the cart: 48 tilts, 44x48, the rail point at (22, 24)
constexpr uint8_t CART_TILTS = 48;
constexpr uint24_t FX_HEAD = 0x00C608, FX_BODY = 0x00C684, FX_GEM = 0x00C7D8;   // the miner's head and body, a diamond
constexpr uint24_t FX_TITLE = 0x00C808;   // the title screen, 128x64 (frame 0 sound off, 1 on)
constexpr int8_t TITLE_BX = 122, TITLE_BY = 38, TITLE_BL = 85;   // where the best score goes on it (the number's right edge, its top, where BEST starts)
constexpr uint24_t FX_LANTERN = 0x00D00C;   // a lantern, 6x8
constexpr uint24_t FX_HOWTO = 0x00D01C;   // the How to Play screen, 128x64
constexpr int8_t HOWTO_BX = 84, HOWTO_BY = 53;   // where the game draws its flashing B button
constexpr uint24_t FX_FONT = 0x00D420;   // the big font then the tiny one: 64 characters of 6 bytes each
