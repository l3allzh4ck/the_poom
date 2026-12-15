# TETHER (GAME SLOT image)

Two climbers tied by one rope swing from ring to ring through the jungle.
Hold a button to hold a ring, let go to drop and swing round your partner,
hold again to grab the next ring. If both let go at once, you both fall.

It is built on its own, not as part of the main firmware, and runs from the
GAME SLOT (`ota_1`, 3712 KB).

## Play

On the title screen UP / DOWN pick a line and A starts it:

| Line | What it does |
| --- | --- |
| `SOLO` | One POOM: LEFT holds the back climber, A the other one |
| `2 POOMS` | One climber per POOM, each player holds A |
| `LEVEL` | NORMAL or HARD (A, LEFT or RIGHT changes it). On HARD a grip runs out after 5 s of holding |

In a game, a quick press in mid air gives the swing a small kick.
Parrots fly in from the right after a blinking arrow; they only fly below the
climbers that hang on rings, through the swing, and cannot hit a climber who
is holding on. Coconuts shake in the canopy under a `!` sign before they drop.

B goes back to the title. Holding B for 1 second goes back to the POOM menu,
and so does LEFT + A + B (the main firmware's exit combo).

### Two POOMs

Load the same `.bin` on both, start it on both and pick `2 POOMS` on both.
They find each other on Wi-Fi channel 1 (ESP-NOW, nothing to set up). The POOM
with the lower Wi-Fi address runs the game and uses its level; it is the
climber that starts on the left. Both screens show the same view, and `YOU`
marks your climber at the start. Both hold A to start, and after a fall
either A starts again. If one POOM goes back or stops answering for 2 s, the
other shows a message and goes back to the title.

## Screen speed

The game talks to the screen at 400 kHz instead of the usual 100 kHz, which
keeps it near 30 frames a second (the number at the bottom right). Hold DOWN
while the game starts to keep 100 kHz if the screen ever shows glitches.

## How it fits the GAME SLOT

Same as `games/poom_espnow_test`: leaving is a restart into the main firmware,
Wi-Fi runs with `nvs_enable = 0` and RAM storage so the POOM's saved Wi-Fi
settings are not touched, and the heap stays out of the LP RAM window of the
`poom_lp_exit_watcher` (`0x50003E00-0x50003FC0`). Best distances are kept in
the `tether` NVS namespace (the same keys the built-in TETHER used).

## Art

`main/tether_art.h` is made by `tools/gen_art.py` (plain Python 3, no extra
packages). Change the art there and run it again from this folder:

```
python tools/gen_art.py
```

## Build

From an ESP-IDF PowerShell window, in this folder:

```
idf.py set-target esp32c5
idf.py build
```

The image is `build\poom_tether.bin`.

Never run `idf.py flash` here: it would write this image over the main
firmware in `ota_0`. Load it through GAME SLOT, or write only `ota_1`:

```
python -m esptool --chip esp32c5 -p COM5 write-flash 0x440000 build\poom_tether.bin
```

Then start it from GAME SLOT > PLAY CURRENT GAME.
