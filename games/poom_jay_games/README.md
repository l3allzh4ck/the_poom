# Jay's Arduboy games for the POOM (GAME SLOT images)

jaychugstein's Arduboy games (https://github.com/jaychugstein, MIT), built as
standalone POOM GAME SLOT images: one `.bin` per game, loaded with
GAME SLOT > LOAD NEW BIN. Pocket Rocket has its own folder
(`games/poom_pocket_rocket`); PolterPoom is a firmware app, not a game image.

Games: Balloon Babe, Billy Graham's Bible Blaster, Buck Off, Cannon Father,
Come On Down, Cryptid Cam, Escape From Earth, Minecart Mayhem, Past Future,
Pocket Panfish, Puck The Duck, Size Matters, The Great Zandor, Tire Tester.

## Build

From an ESP-IDF PowerShell, in this folder:

    idf.py set-target esp32c5
    .\build_all.ps1

Every game is built in turn and copied to `out\<Game>.bin`; the list at the
end says which built. One game only: `.\build_all.ps1 TireTester`, or
`idf.py -DJAY_GAME=TireTester build` (the image is then
`build\poom_jay_games.bin`).

Copy the `.bin` files to the SD card's apps folder and pick one with
GAME SLOT > LOAD NEW BIN.

## Playing

- The POOM's arrows, A and B are the Arduboy's.
- Hold LEFT + A + B for 1 second to go back to the POOM menu.
- Sound: each game's own sound screen, or hold B and press UP (on) or DOWN
  (off) while the game starts, as on the Arduboy.
- Hold UP while a game starts to light the whole screen (the Arduboy's
  flashlight); the game starts when UP is let go.
- Hold DOWN while a game starts to run the screen at 100 kHz instead of 400 kHz.
- Saves and high scores are kept in NVS, separately for each game.

## How it works

- `main/jay/<Game>/`: Jay's game, unchanged (see THIRD_PARTY.md for commits).
- `main/shim/`: the Arduino, Arduboy2, Sprites, ArduboyFX, ArduboyTones,
  ArduboyPlaytune, EEPROM and AVR headers the games include.
- `main/core/`: the Arduboy library code behind those headers.
- `main/jh_hw.c`: the POOM side: screen, buttons, buzzer, clock, saves, exit.
- `main/protos/<Game>/`: a header added before a game's `.ino`, only where a
  game needs one.

Differences from the Arduboy, handled in the adapter:

- A plain `char` is signed on the Arduboy and unsigned on the POOM, so the
  games are built with `-fsigned-char`.
- Pointers are 32 bits, so `pgm_read_word()` on a table of pointers reads a
  whole pointer.
- `random()` is AVR libc's generator, so random ranges and sequences behave
  as on the Arduboy.
- FX art is built into the image and read from flash; the FX save block is
  kept in NVS.
- The POOM has one buzzer: ArduboyTones plays on it as on the Arduboy; with
  ArduboyPlaytune (Bible Blaster) a sound effect plays over the music while it
  lasts.
- ArduboyFX's portable `drawBitmap()` has two mode tests fixed and keeps the
  screen index to 16 bits, as the AVR code does.
- Puck The Duck reads 9-byte structs from its FX data, so its structs are
  packed as on the Arduboy, and plain-number calls to its `sx()`/`sy()` go to
  the 16-bit version as they do on the Arduboy (`main/protos/PuckTheDuck`).
- The POOM has no RGB LED, so LED calls do nothing.

## Known issue

Size Matters copies some menu and intro texts (up to 55 characters) into a
24-character text buffer (`tb` in `SizeMatters.ino`). On the Arduboy the extra
characters land in the memory after it; on the POOM they may overwrite another
of the game's variables. Jay's file is left unchanged here; making `tb` 64
characters long fixes it.
