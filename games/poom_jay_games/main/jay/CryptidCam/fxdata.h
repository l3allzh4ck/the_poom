// made by art/make_art.py: do not edit by hand
#pragma once
#include <ArduboyFX.h>
constexpr uint16_t FX_DATA_PAGE = 0xFFD0;   // 8192 bytes of FX data
constexpr uint16_t FX_SAVE_PAGE = 0xFFF0;   // a 4K block for the best score
constexpr uint24_t FX_BIGFOOT  = 0x000000;   // Bigfoot: standing, walking 1, roaring, walking 2, 3; then the same facing left
constexpr uint24_t FX_MOTH     = 0x00043C;   // Mothman: wings up, wings down, perched
constexpr uint24_t FX_NESSIE   = 0x000626;   // Nessie, facing left, then right
constexpr uint24_t FX_HUMP     = 0x0006EA;   // one of Nessie's humps
constexpr uint24_t FX_ALIEN    = 0x000706;   // the alien: standing, walking, waving
constexpr uint24_t FX_UFO      = 0x00082A;   // the UFO, its rim lights in 2 places
constexpr uint24_t FX_SHIP     = 0x00091E;   // the crashed saucer
constexpr uint24_t FX_BIRD     = 0x000AF2;   // the bird, wings up and down
constexpr uint24_t FX_TREE     = 0x000B12;   // a pine tree
constexpr uint24_t FX_CACTUS   = 0x000CA2;   // a cactus (the crash site's "trees")
constexpr uint24_t FX_CLOUD    = 0x000DEA;   // a cloud
constexpr uint24_t FX_ROCK     = 0x000EF0;   // a boulder
constexpr uint24_t FX_MOON     = 0x000FC6;   // the moon
constexpr uint24_t FX_ICON     = 0x000FFE;   // the little camera by the photo count
constexpr uint24_t FX_SCULDER  = 0x001018;   // Sculder in his hole
constexpr uint24_t FX_DIRT     = 0x001050;   // the dirt round his hole
constexpr uint24_t FX_PUFF1    = 0x001082;   // smoke, size 1
constexpr uint24_t FX_PUFF2    = 0x001090;   // smoke, size 2
constexpr uint24_t FX_PUFF3    = 0x0010A2;   // smoke, size 3
constexpr uint24_t FX_PUFF4    = 0x0010CA;   // smoke, size 4
constexpr uint24_t FX_PUFF5    = 0x0010FA;   // smoke, size 5
constexpr uint24_t FX_ABUTTON  = 0x001132;   // A, in a circle
constexpr uint24_t FX_BBUTTON  = 0x001148;   // B, in a circle
constexpr uint24_t FX_SPEAKER  = 0x00115E;   // the speaker: on, off
constexpr uint24_t FX_TITLE    = 0x001174;   // the title (masked, over the hills)
constexpr uint24_t FX_AGENT    = 0x001978;   // Agent Sculder, 48x64
constexpr uint24_t FX_TEXT     = 0x001AFC;   // Sculder's bubbles, 96 bytes each (see art/speech.py)
