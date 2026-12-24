# HOT POTATO (GAME SLOT image, two POOMs)

One POOM starts with the potato. Press A to throw it to the other POOM. A
hidden fuse burns down (somewhere between 10 and 45 seconds, different every
round) and whoever is holding the potato when it runs out loses.

It is built on its own, not as part of the main firmware, and runs from the
GAME SLOT (`ota_1`, 3712 KB). Load the same `.bin` on both POOMs.

## Play

1. Start HOT POTATO on both POOMs and press A on both. They find each other on
   Wi-Fi channel 1 (ESP-NOW, nothing to set up).
2. 3, 2, 1: one POOM starts with the potato (random in the first round, the
   loser starts after that).
3. A throws the potato. After a catch you can throw it on once it has landed.
4. When the fuse runs out the potato shakes, swells and blows up on whoever
   holds it. If it runs out while the potato is in the air, it blows up as it
   lands, because the catcher is left holding it.
5. A on either POOM starts the next round once the result is up.

B goes back to the title. Holding B for 1 second goes back to the POOM menu,
and so does LEFT + A + B (the main firmware's exit combo). If the other POOM
leaves or stops answering for 2 s, a message shows and the game goes back to
the title.

## LEDs

The POOM the potato blows up on lights its LEDs like a blast: a red flicker
while it shakes, a bright yellow flash, a red, orange and yellow fireball that
dies down, then a dim ember glow. The POOM that survives pulses green until
the next round.

## How it works

The POOM with the lower Wi-Fi address runs the game (and is the only one that
knows the fuse). It sends what to show to the other POOM every frame; the
other POOM sends its A presses back. Leaving is a restart into the main
firmware, Wi-Fi runs with `nvs_enable = 0` and RAM storage so the POOM's saved
Wi-Fi settings are not touched, and the heap stays out of the LP RAM window
of the `poom_lp_exit_watcher`, the same as `games/poom_tether`.

The screen runs at 400 kHz; hold DOWN while the game starts to keep 100 kHz.

## Art

`main/hp_art.h` is made by `tools/gen_art.py` (Python 3 with Pillow). Change
the art there and run it again from this folder:

```
python tools/gen_art.py
```

## Build

From an ESP-IDF PowerShell window, in this folder:

```
idf.py set-target esp32c5
idf.py build
```

The image is `build\poom_hot_potato.bin`. Copy it to the SD card's `apps`
folder and use GAME SLOT > LOAD NEW BIN on each POOM.

Never run `idf.py flash` here: it would write this image over the main
firmware in `ota_0`.
