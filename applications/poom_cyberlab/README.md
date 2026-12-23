# CyberLab v0.7.5: terminal edition

A fictional, offline Red Team training game for the POOM. Everything you
"hack" is made up and lives in memory: no real network, box or radio is
touched. Launch it from **THE GAMER → GAME SLOT**.

## Opening

The game opens on a terminal that types a short boot log, letter by
letter with a block cursor: "Terminal online", "Authenticating login",
"...Successful", "1 New Message:", "Follow the white rabbit...". Then
falling-character rain wipes the words away and uncovers a large CyberLab
title in their place, and the menu appears. Each letter of the boot log
makes a soft click, and one LED blinks along with the cursor. Any button
skips straight to the menu.

## Main menu

The menu looks like the in-game command line. The top shows a short line
about the highlighted choice, then a line separates it from the prompt:

```
$ ./bravo-2
```

- **Up/Down** rolls the highlighted part, like the reel in the game.
- **Left/Right** moves between the two parts: the level (alpha, bravo,
  charlie, delta, echo) and the category number after the dash.
- **A** runs it from either part. **B** asks "Leave? A: Yes  B: No".

The first part also rolls to `settings` and `exit`. Categories are
1 Mixed, 2 General Skills, 3 Cryptography, 4 Forensics, 5 Reverse Engineering
and 6 Custom. General Skills and Forensics are built. 3 and 5 show a padlock
and say "Coming soon.", and Mixed and Custom pick from the built ones. Custom
opens a checklist with a tick box beside each category: A ticks or unticks
the highlighted one, A on Start begins, B goes back.

## Settings

`$ ./settings` has sound on/off, volume, lights on/off and brightness.
Up/Down pick a row, Left/Right or A change it, B goes back. The choices are
saved on the POOM and kept between games.

## Sound and lights

Short buzzer tunes and LED effects play on key presses, running a command,
unlocking a kit, the paw hint, an error and a win, and the LEDs pulse green
on the title screen. Each volume step is louder than the one below it. Settings turns each off
or sets its level.

## Playing

The screen is a bare terminal, with a line between the story above and
the command line below. An unknown contact types out your brief and
sometimes nudges you. You build commands with the buttons, no typing:

- **Up/Down** changes the highlighted part of the command. The choices
  before and after it show above and below, and the reel rolls one place
  each press, the same way as the menu values.
- **Left/Right** moves between the parts, for example `cat` then the file.
- **A** runs the command. A also skips typing that's still printing.
- **Hold A** shows help for the command: what it does and its format.
- **B** clears the highlighted part, then steps left. On the first part
  it asks whether to leave the case.
- **Hold B and press Up/Down** to scroll back through the terminal. Any
  arrow on its own jumps back to the bottom.

Arrows act the moment they're pressed. A acts when it's released (so a
hold can open help instead), and B acts on release unless it was held to
scroll. Quick taps queue up rather than getting lost.

Files and folders only become choices after `ls` has shown them, and
hidden ones need `ls -a`. Paths you've been told about become `cd`
choices too, like `cd /srv/ops`.

If you're stuck for a while, a small paw print flashes twice beside the
file or folder you need, when it's on the reel: after 3 commands on Cyber
Noob, 6 on Beginner, 10 on Intermediate, and never on Advanced or
F Society.

Reading a `.kit` file unlocks a new command, with the falling-character
rain. Its lines land out of the rain and settle onto white bars, and the
LEDs blink green three times. A or B skips straight back to the terminal. Commands from easier levels are ready from the start. Each level's
own commands come from kits you find along the way.

You win by finding the target file and decoding or reading it: its
contents are the "flag". Later levels let you find the target before you
have the tool to read it. The win screen then paints a white rabbit out of
the rain (original art in `rabbit_art.h`), "Case Complete" lands on white
bars beside it, and the rain drains away.

## Forensics

You're on a laptop seized from the attacker. A short look round with `ls`
and `cd` finds the evidence, then each file gives up one layer: a piece of
the story and the way to the next file. The last layer shows what they
took. There's no ssh: it all happens on the one machine.

| Level | Tools it adds (from kits) |
| --- | --- |
| Cyber Noob | exiftool on a photo, strings on a note |
| Beginner | file (a "photo" that's really a zip), unzip, strings piped into grep |
| Intermediate | xxd to fix a wiped picture header, base64 -d, binwalk -e |
| Advanced | tshark with the right filter, fls and icat for a deleted file |
| F Society | longer chains that mix all of them |

Red herrings are files whose names lie, like a `.jpg` that's only text, and
tools that find nothing on the wrong file. Each run picks different layers
in a different order.

## Categories and levels

The menu's category number picks the picoCTF-style category. Only **General Skills**
is built so far.

| Level | New commands (from kits) | Boxes | Contact |
| --- | --- | --- | --- |
| Cyber Noob | ls, cd, cat, pwd at start, ssh from a kit | 2 | says the next step |
| Beginner | ls -a, grep, strings, exiftool, unzip, echo | 2-3 | nudges when stuck |
| Intermediate | ls -la, pipes, base64 -d, git, curl -I, nc | 3 | vague hints |
| Advanced | sudo -l / sudo, gcc and ./program, wget | 3-4 | brief only |
| F Society | nmap, searchsploit | 3-4 | brief only |

In the menu the levels are alpha (Cyber Noob) to delta (Advanced), and echo
is F Society. F Society builds on Advanced: most new boxes have to be scanned
with `nmap` to see their ports and service versions, and `searchsploit` on a
version shows the known hole that gets you in. The targets are invented
companies, and the scans and exploits are only game text.

## How cases vary

Every case is built fresh from a seed, so no two runs follow the same route.
From Beginner up:

- **Route shape:** the hops between boxes can come early, late or anywhere,
  and in a return trip the target waits back on the first box.
- **Tools:** each case draws a different handful of its level's tools, in a
  different order.
- **Two ways in:** some boxes have a spare login hidden somewhere else, like
  a line in `auth.log` that `grep admin` finds.
- **False leads:** old logins that fail at `ssh`, and notes that point at
  folders with nothing useful in them.
- **Endings:** Advanced and F Society targets are root-only or encrypted. The
  decoder is downloaded with `wget` in some cases and left beside the file in
  others, and F Society needs a scan for most hops, not all.

Cyber Noob keeps one simple route, since it's the tutorial.

## Code layout

- `cl.h`, `cl_world.c`: the case generator (boxes, folders, clues, kits).
- `cl_cmd.c`: the simulated shell: command slots, choices and output.
- `cl_text.c`: the contact's brief, nudges and sign-off.
- `cl_ui.h`, `cl_ui.c`, `cl_gfx.c`: screens, typing, rain and drawing.
- `cl_fx.h`, `cl_fx.c`: buzzer tunes, LED effects and saved settings.
- `poom_cyberlab.c`: device glue: buttons in, frames out.

The game files are plain C11 with no device headers, so all of it runs in
the host tests below. A new category can add its own generator and
commands beside `cl_world.c` and `cl_cmd.c`.

## Host tests

From this directory, with a C compiler:

```sh
F=../../modules/poom_arduboy_display/poom_arduboy_font5x7.c
SRC="cl_world.c cl_cmd.c cl_text.c cl_ui.c cl_gfx.c $F"
FLAGS="-std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined"
cc $FLAGS $SRC tests/walk.c tests/test_engine.c -o /tmp/cl_engine && /tmp/cl_engine
cc $FLAGS $SRC tests/walk.c tests/test_ui.c -o /tmp/cl_ui && /tmp/cl_ui 250
cc $FLAGS $SRC tests/test_fuzz.c -o /tmp/cl_fuzz && /tmp/cl_fuzz 400
cc $FLAGS $SRC tests/walk.c tests/test_variety.c -o /tmp/cl_var && /tmp/cl_var
```

- `test_engine` solves 3,000 cases per level with a walkthrough bot.
  `/tmp/cl_engine LEVEL SEED` prints one solve step by step.
- `test_ui` plays whole cases through the button handler only.
- `test_fuzz` mashes random buttons and checks nothing breaks.
- `test_variety` checks spare logins work, old logins fail, and every
  route shape turns up.

`tests/play.c` is a text preview: one key per line (w/s/a/d, x for A,
h for hold A, b for B, q to quit), and it prints the screen.

## Game Slot build

Use ESP-IDF 6.1 from the standalone directory, in its own build folder:

```sh
cd standalone
idf.py -B build/slot -D IDF_TARGET=esp32c5 build
```

The OLED runs at 400 kHz in CyberLab for smoother drawing. Hold Down while
it starts to keep the normal 100 kHz.

The version is set in `standalone/CMakeLists.txt` (`PROJECT_VER`). Name each
built file after it, like `cyberlab-v0.7.5.bin`.

Copy only `build/slot/cyberlab.bin` to the SD card and pick **THE GAMER →
GAME SLOT → LOAD NEW BIN**. Leave from the main menu with B, then A, or run `exit`. The POOM restarts
into its normal menu, the same way the other Game Slot games leave.
