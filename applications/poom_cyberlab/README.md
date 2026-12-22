# CyberLab: terminal edition

A fictional, offline Red Team training game for the POOM. Everything you
"hack" is made up and lives in memory: no real network, box or radio is
touched. Launch it from **THE GAMER → GAME SLOT**.

## Opening

The game opens on a terminal that types a short boot log, letter by
letter with a block cursor: "Terminal online", "Authenticating login",
"...Successful", "1 New Message:", "Follow the white rabbit...". Then
falling-character rain wipes the words away and uncovers a large CyberLab
title in their place, and the menu appears. Any button skips straight to
the menu.

## Start menu

```
$ start
Difficulty:
   Cyber Noob
Category:
   Mixed
```

- **Left/Right** moves between Difficulty and Category. A small blinking
  ^/v marker sits beside the value you're changing.
- **Up/Down** rolls the value like a slot-machine reel: the old word
  slides out and thins away while the next one slides in.
- **A** on Difficulty moves to Category. **A** on Category starts a case.
- **B** asks "Leave? A: Yes  B: No".

Category rolls through Mixed, General Skills, the categories that aren't
built yet (greyed, with a padlock), and Custom. Custom opens a checklist
with [x]/[ ] beside each category: A ticks or unticks the highlighted one,
A on Start begins, B goes back.

## Playing

The screen is a bare terminal. An unknown contact types out your brief and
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
Noob, 6 on Beginner, 10 on Intermediate, and never on Advanced.

Reading a `.kit` file unlocks a new command, with the falling-character
rain. Its lines land out of the rain and settle onto white bars; A or B
continues. Commands from easier levels are ready from the start. Each level's
own commands come from kits you find along the way.

You win by finding the target file and decoding or reading it: its
contents are the "flag". Later levels let you find the target before you
have the tool to read it. The win screen then paints a white rabbit out of
the rain (original art in `rabbit_art.h`), "Case Complete" lands on white
bars beside it, and the rain drains away.

## Categories and levels

The menu's Category field lists the picoCTF-style categories. Only
**General Skills** is built so far, so Mixed and Custom play General
Skills cases for now. The others show greyed out with a padlock.

| Level | New commands (from kits) | Boxes | Contact |
| --- | --- | --- | --- |
| Cyber Noob | ls, cd, cat, pwd at start, ssh from a kit | 2 | says the next step |
| Beginner | ls -a, grep, strings, exiftool, unzip, echo | 2 | nudges when stuck |
| Intermediate | ls -la, pipes, base64 -d, git, curl -I, nc | 3 | vague hints |
| Advanced | sudo -l / sudo, gcc and ./program, wget | 3-4 | brief only |

## Code layout

- `cl.h`, `cl_world.c`: the case generator (boxes, folders, clues, kits).
- `cl_cmd.c`: the simulated shell: command slots, choices and output.
- `cl_text.c`: the contact's brief, nudges and sign-off.
- `cl_ui.h`, `cl_ui.c`, `cl_gfx.c`: screens, typing, rain and drawing.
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
```

- `test_engine` solves 3,000 cases per level with a walkthrough bot.
  `/tmp/cl_engine LEVEL SEED` prints one solve step by step.
- `test_ui` plays whole cases through the button handler only.
- `test_fuzz` mashes random buttons and checks nothing breaks.

`tests/play.c` is a text preview: one key per line (w/s/a/d, x for A,
h for hold A, b for B, q to quit), and it prints the screen.

## Game Slot build

Use ESP-IDF 6.1 from the standalone directory, in its own build folder:

```sh
cd standalone
idf.py -B build/slot -D IDF_TARGET=esp32c5 build
```

Copy only `build/slot/cyberlab.bin` to the SD card and pick **THE GAMER →
GAME SLOT → LOAD NEW BIN**. Leave from the start menu with B, then A. In the standalone
Game Slot, exit shows a closed screen: press A to reopen CyberLab or power
off and on to boot POOM.
