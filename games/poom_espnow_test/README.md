# POOM ESP-NOW link test (GAME SLOT image)

A tiny standalone game image that checks ESP-NOW between two POOMs.
It is built on its own, not as part of the main firmware, and runs from the
GAME SLOT (`ota_1`, 3712 KB).

## What it shows

Load the same `.bin` on both POOMs and start it on both.

| Line | Meaning |
| --- | --- |
| `ESP-NOW ABCD` | Last 4 hex digits of this POOM's Wi-Fi MAC |
| `PEER ABCD -40dBm` | The other POOM and its signal strength |
| `SENT / FAIL` | PINGs sent, and sends the radio refused |
| `HEARD` | PINGs heard from the other POOM |
| `REPLIES (x%)` | Answers to our PINGs, and the share of PINGs answered |
| `RTT / AVG` | Round trip in ms, last and average of the last 16 |
| `EVERY / RAM` | Send interval, and free internal RAM |

Buttons: UP faster, DOWN slower, A pause, RIGHT reset counters,
hold B for 1 second to switch Wi-Fi off and go back to the POOM menu.
LEFT + A + B (the main firmware's exit combo) also works.

## How it fits the GAME SLOT

- A GAME SLOT image is a full ESP-IDF app. The main firmware streams it into
  `ota_1` and restarts. The POOM bootloader hook arms `ota_0` for the next
  boot, so leaving the game is a restart, and the main firmware starts fresh.
  The main firmware's Wi-Fi state never carries over, in either direction.
- Wi-Fi runs with `nvs_enable = 0` and RAM storage, so the POOM's saved
  Wi-Fi settings are not touched.
- The image keeps its heap out of the LP RAM window used by the
  `poom_lp_exit_watcher` loop (`0x50003E00-0x50003FC0`), because Wi-Fi
  allocates a lot.
- Channel 1, 2.4 GHz only, broadcast packets, no pairing needed.

## Build

From an ESP-IDF PowerShell window, in this folder:

```
idf.py set-target esp32c5
idf.py build
```

The image is `build\poom_espnow_test.bin`.

Never run `idf.py flash` here: it would write this image over the main
firmware in `ota_0`. Load it through GAME SLOT, or write only `ota_1`:

```
python -m esptool --chip esp32c5 -p COM5 write-flash 0x440000 build\poom_espnow_test.bin
```
