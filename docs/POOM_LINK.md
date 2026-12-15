# POOM LINK

POOM LINK lets two or more POOMs find each other over ESP-NOW and swap short
preset messages. It is a proof of concept for POOM-to-POOM features, and it
doubles as a range test.

Open it from **THE MAKER > POOM LINK** on each POOM.

## Screen

```text
POOM LINK          CH6
PEER D4E5F6 -58dBm
[#########     ] LOSS 3%
THEY HEAR ME -61dBm
IN  COME HERE
<HELLO!>        A:SEND
```

- **PEER**: the last three bytes of the other POOM's Wi-Fi MAC and how strongly
  this POOM hears it. Shows `SEARCHING` with this POOM's own tag until another
  POOM is heard, and `LOST 12s` when it has not been heard for 2 seconds.
- **Bar**: the same signal strength, from -95 dBm (empty) to -35 dBm (full).
- **LOSS**: share of the other POOM's hellos missed over the last 32 (about
  8 seconds).
- **THEY HEAR ME**: how strongly the other POOM hears this one, taken from its
  hellos, so both directions of the link show on each screen.
- The fifth line shows the latest message, received (`IN`) or sent (`OUT`, with
  `...`, `OK` once the other POOM confirmed it, or `FAIL` after 6 tries).
- The header shows `1/2` when more than one POOM is in range.

## Buttons

| Button | Action |
| --- | --- |
| LEFT / RIGHT | Pick a preset message |
| A | Send the preset to the POOM on screen |
| UP / DOWN | Switch to another POOM when more than one is in range |
| B | Back to the menu |

Sounds: two rising beeps when a POOM is found or comes back, one low beep when
it is lost, a two-tone chirp for an incoming message, a short tick when a sent
message is confirmed and a low buzz when it fails.

## How it works

- Wi-Fi starts in station mode on channel 6 (2.4 GHz) through `poom_espnow`,
  with power save off. Every POOM broadcasts a 43-byte hello every 250 ms
  (with random jitter so two POOMs do not stay in step).
- Messages are broadcast frames addressed to one POOM by MAC and resent every
  250 ms, up to 6 times, until that POOM answers with an acknowledgement. The
  receiver shows each message once and acknowledges every copy.
- Frames start with `PLNK` and a version byte; anything else on the channel is
  ignored.
- Frames are not encrypted. Anyone nearby can read them, so only presets are
  sent.
- Opening the app turns off any Wi-Fi the POOM was using, and leaving it turns
  Wi-Fi off again.

ESP-NOW only reaches POOMs within radio range. It does not travel over the
internet.

## Range testing

Start POOM LINK on both POOMs and walk one away. Watch PEER, THEY HEAR ME and
LOSS; the low beep marks where the link drops. Line of sight and holding the
POOMs up off the body both help.
