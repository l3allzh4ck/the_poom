# CyberLab v0.6.0

Launch via **THE GAMER → GAME SLOT**. Up and Down move through menus.
A selects. B returns except on Home, where it does nothing. Hold A on a command or log entry for the glossary.
Use Left and Right to turn pages. From the notebook, B offers to discard
the case. On the success screen, A starts another case and B returns home.
In a result, A returns to the file list and B steps back to the last
command or option. In a folder, B goes up one level. At the root, B opens
the notebook. Select Notebook below Parent folder to keep your place.
B or the first notebook option resumes that folder. Use Exit mission
to leave from there.
No progress is written to POOM settings or the SD card.

## Choose a case

Select a team, then use Up/Down to highlight a category. A toggles it.
Right opens its skills. Toggle with A and return with B. At least one
visible category and one skill per category stay enabled. Continue opens
difficulty selection. Filters last until you leave the game.

Cases pick one enabled category per run. General Skills retains the
original terminal practice options. Forensics covers hidden files, binary
inspection and timelines. For the original Blue investigation, select
only Forensics and only Timelines. Cryptography includes Base64, Caesar
shifts and hash comparisons. Reverse Engineering links text from a
fictional app to its likely purpose. Web cases use different evidence on
each team. Binary Exploitation is Red only.

In a story, choose with Up/Down and A. Incorrect choices explain the
mistake and allow a retry. Some stories return after terminal play.
In story-only cases, B from the flag opens the notebook for review.

## Terminal cases

Select a file or folder with A, then choose any collected command.
Each row shows the command and target. A trailing ~ shortens a long filename on screen only. The bottom line previews the command. Press A to run it or choose an
option. Hold A for help. Try selecting start.txt and choosing cat.
Selecting a folder and running cd enters it. Running ls lists its contents
without changing folders. Select This folder to list the current location.

- **Cyber Noob** has two trail steps. A small left arrow marks the
  suggested command. If it is off screen, the banner points to it.
- **Beginner** has three steps and no suggestion arrows. On both guided
  levels ls -a is a separate command once collected, grep supplies the
  log tag and the flag fills automatically.
- **Intermediate** has four steps. Choose a grep word and, after finding
  all.kit, choose between plain ls and -a. The first three Intermediate
  terminal cases in a session include extra error tips. On Submit flag,
  use Up/Down to select each finding and A to confirm. B edits the
  previous half. Check the order in the brief before submitting.

- **Advanced** has five steps and extra decoy folders. There are no hints,
  suggestion arrows or error tips. Build both flag halves from Findings.
  For grep words and command options, Up/Down cycles through characters,
  Right adds a character, Left deletes one, A runs and B goes back.
  Leave the option blank for ordinary ls. Use -a for hidden files after
  collecting the kit and -d for base64.

Start with ls, cd and cat. Read start.txt, follow the folder note and
use cat on a .kit file to collect a tool. Press A to dismiss the NEW TOOL
card. Some kits can be collected early. A new case clears the inventory.
If you find a locked file first, return after acquiring its tool. Use
ls -a to list hidden entries after unlocking the option. On noisy logs,
use grep with the tag named by the note. Up/Down scrolls long output.

Findings opens the newest instruction. Up/Down cycles through earlier
notes, filtered pointers and recovered pairs. Rereading a clue leaves
its original position intact. Listings and dead ends stay out of the log.
 An exclamation mark marks an expired
number. With split clues enabled, a clue can supply a pair before the final
step. Otherwise the last file supplies both halves. Each new case is
replayed using the simulation handlers before play. All data is fictional.

## Blue Team

Pin three entries in chronological order. Open a pinned entry and press
A again to remove it. Submit shows the timeline. Choose the affected
host with Up/Down and press A to submit. Intermediate uses four hosts and hides the account on AUDIT.
Advanced uses five hosts and only AUTH shows the account. Match ACL and AUDIT to the login using host and time.

## Host preview and regression tests

From this directory, with a C11 compiler available, run

```sh
cc -std=c11 -Wall -Wextra -Werror lab.c notebook.c cases.c glossary.c red.c red_ui.c tests/play.c -o /tmp/cyberlab
/tmp/cyberlab RB01-FFFF-12345678
cc -std=c11 -Wall -Wextra -Werror lab.c notebook.c cases.c glossary.c red.c red_ui.c tests/test_lab.c -o /tmp/test_lab
/tmp/test_lab
cc -std=c11 -Wall -Wextra -Werror lab.c notebook.c cases.c glossary.c red.c red_ui.c tests/test_red.c -o /tmp/test_red
/tmp/test_red
cc -std=c11 -Wall -Wextra -Werror lab.c notebook.c cases.c glossary.c red.c red_ui.c tests/test_guide.c -o /tmp/test_guide
/tmp/test_guide
cc -std=c11 -Wall -Wextra -Werror lab.c notebook.c cases.c glossary.c red.c red_ui.c tests/test_cases.c -o /tmp/test_cases
/tmp/test_cases
```

The preview accepts one button per line. Use w/s to move, a to select, b
to go back, h for help, j/l to page and q to quit. Pass a numeric seed to start from
the main menu or pass either team’s case ID to reproduce its brief and world
on the same release. The first two characters encode team (R/B) and
difficulty (N/B/I/A). Two hexadecimal digits encode category ticks.
The next four encode skill ticks, low bits first in category order
(5, 3, 3, 1, 2, 2 bits). The final eight encode the seed. Session history, including
the Intermediate tips counter, is separate from the generated world.
The tests exercise 10,000 seeds for each team and difficulty, including
incorrect answers, case replay and reset. No host program links into
firmware. They exercise the notebook and game rules without device drivers.

## Game Slot build

Use ESP-IDF 6.1 from the standalone directory. Build in a separate directory
from the full POOM project.

```sh
cd standalone
idf.py -B build/slot -D IDF_TARGET=esp32c5 build
```

Copy only `build/slot/cyberlab.bin` to the SD card. Select **THE GAMER →
GAME SLOT → LOAD NEW BIN**. This replaces the previous game in ota_1.
Do not install the main POOM image, partition table or bootloader as a game.
Exit releases CyberLab and publishes poom/menu/resume. In a build
integrated with POOM this resumes its menu. In the standalone Game Slot
the base launcher is a separate image. Exit shows a closed screen without
restarting. Press A to reopen CyberLab or power off and on to boot POOM.
The one-shot bootloader already selects ota_0 for the next power-on.
The game does not initialize POOM settings.

For first-launch issues capture serial output starting before selection.
Look for the reset reason and CyberLab startup, notebook and exit messages.
