# Pocket Rocket for the POOM (GAME SLOT image)

Pocket Rocket is jaychugstein's Arduboy FX lander game
(https://github.com/jaychugstein/Pocket-Rocket, MIT, see `main/jay/LICENSE`).
This folder builds it as a standalone POOM GAME SLOT image.

- `main/jay/` is Jay's game from commit bb1e5d5 (V1.1.1), unchanged:
  `game.cpp`, `fxdata.h`, `tables.h`, `screens.h` and the FX data `fxdata/fxdata.bin`.
- `main/shim/` is just enough of the Arduino, Arduboy2, ArduboyFX and AVR
  headers for the game: the FX data is built into the image, saves go to NVS.
- `main/pr_hw.c` is the POOM side: screen, buttons, 60 frames a second, exit.

Differences from the Arduboy, handled here:

- A plain `char` is signed on the Arduboy and unsigned on the POOM, so
  `game.cpp` is built with `-fsigned-char`.
- Pointers are 32 bits, so `pgm_read_word()` reads at the value's own size
  (the game reads its string tables with it).
- The game uses its own random numbers, not `rand()`, so nothing changes there.
- It has no sound.

Build (ESP-IDF, from this folder):

    idf.py set-target esp32c5
    idf.py build

Copy `build/poom_pocket_rocket.bin` to the SD card's apps folder and pick it
with GAME SLOT > LOAD NEW BIN. Hold UP for 1.5 s to go back to the POOM menu.
