# Third-party code in this folder

## Jay's games (main/jay/)

Each folder in `main/jay/` is one of jaychugstein's games, copied unchanged
from his GitHub repository (https://github.com/jaychugstein), MIT licence:
see the `LICENSE` file in each game's folder.

| Folder | Repository | Commit |
|---|---|---|
| BalloonBabe | Balloon-Babe | cfa67be |
| BibleBlaster | Billy-Grahams-Bible-Blaster | 1167f57 |
| BuckOff | Buck-Off | 44f5d8c |
| CannonFather | Cannon-Father | 009fc91 |
| ComeOnDown | Come-On-Down | 3113a2c |
| CryptidCam | Cryptid-Cam | 4e53283 |
| EscapeFromEarth | Escape-From-Earth | f9ef1ff |
| MinecartMayhem | Minecart-Mayhem | 4393708 |
| PastFuture | Past-Future | bf91670 |
| PocketPanfish | Pocket-Panfish | 6cf12bc |
| PuckTheDuck | Puck-The-Duck | 844847c |
| SizeMatters | Size-Matters | 17e09cc |
| TheGreatZandor | The-Great-Zandor | 33e5a37 |
| TireTester | Tire-Tester | bfa9746 |

Only the game sources (`.ino`, `.cpp`, `.h`) and the FX art the game reads
(`fxdata/fxdata-data.bin`, or `fxdata/fxdata.bin` where the data is not split
from the save block) are copied.

## Arduboy libraries (main/core/, main/shim/)

The adapter follows the Arduboy libraries' APIs and reuses parts of their
portable code. Their licences are in `licenses/`.

- Arduboy2 (https://github.com/MLXXXp/Arduboy2, commit bc460a2): BSD 3-clause,
  with parts under the BSD 2-clause and other licences listed in
  `licenses/Arduboy2-LICENSE.txt`. Used in `main/core/ab_core.cpp` (drawing,
  sprites, buttons, frame timing) and `main/shim/Arduboy2.h`, `Sprites.h`.
- ArduboyFX (https://github.com/mrblinky/ArduboyFX, commit 4d0270d): CC0 1.0,
  `licenses/ArduboyFX-LICENSE.txt`. Used in `main/core/ab_fx.cpp`
  (`drawBitmap`) and `main/shim/ArduboyFX.h`.
- ArduboyTones (https://github.com/MLXXXp/ArduboyTones, commit 972fe81): MIT,
  Copyright (c) 2017 Scott Allen, `licenses/ArduboyTones-LICENSE.txt`.
  `main/shim/ArduboyTonesPitches.h` is the library's file; the API in
  `main/shim/ArduboyTones.h` and `main/core/ab_sound.cpp`.
- ArduboyPlaytune (https://github.com/arduboy/ArduboyPlaytune, commit 493d3c9):
  MIT, `licenses/ArduboyPlaytune-LICENSE.txt`. The note table and the score
  format in `main/core/ab_sound.cpp`.
