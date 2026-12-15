# CHESS LINK

CHESS LINK lets two POOMs play chess against each other over ESP-NOW. There is
no computer opponent: each POOM is one player.

Open it from **THE GAMER > CHESS LINK** on both POOMs.

## Starting a game

1. Open CHESS LINK on both POOMs. Each lists the other POOMs it hears, by the
   last three bytes of their Wi-Fi MAC and signal strength.
2. Pick the other POOM with UP/DOWN and press A on both. A POOM that has
   pressed A for you shows `READY` next to its name.
3. The game starts once both have pressed A. Colours are random for the first
   game with that POOM and swap for every rematch.

## Screen

The board fills the left half, with your own pieces at the bottom. Solid
pieces are white, outlined pieces are black, and dark squares are dotted.
The right half shows:

- your colour (`YOU WHITE` / `YOU BLACK`)
- whose move it is (`YOUR MOVE` blinks when it is yours)
- `CHECK!` when the side to move is in check, or `DRAW SENT` after you offer a
  draw
- the last move, like `12.e7-e5`
- `LINK -58` (signal from the other POOM, in dBm) or a blinking `LINK LOST`

## Buttons

| Button | On the board |
| --- | --- |
| Arrows | Move the cursor (it wraps round the edges) |
| A | Pick up one of your pieces (dots show where it can go), then press A on a dot to move |
| B | Put the piece down again; with nothing picked up, open the game menu |

Game menu (UP/DOWN, A to pick, B to close): **RESUME**, **OFFER DRAW**,
**RESIGN** (asks again first) and **LEAVE**. Leaving keeps the game: open
CHESS LINK again and it carries on.

When a pawn reaches the last rank, LEFT/RIGHT pick queen, rook, bishop or
knight and A confirms.

When the other player offers a draw, A accepts and B declines. An offer lapses
once either side moves.

After the game, A asks for a rematch and B goes back to the menu.

## Rules

Only legal moves are allowed, including castling, en passant and promotion.
The game ends by checkmate, resignation, stalemate, agreed draw, the 50-move
rule (applied automatically), threefold repetition (automatic) or when
neither side has enough pieces left to mate.

## How it works

- Wi-Fi starts in station mode on channel 6 through `poom_espnow`, like POOM
  LINK. Each POOM broadcasts a 65-byte `PCHS` frame about four times a second.
- The frame carries the whole game: board, side to move, castling rights, en
  passant square, move counters, result, the last move and a version number
  that goes up with every change (a move, a resignation, an agreed draw).
- A POOM takes the other POOM's copy whenever its version is higher. A lost
  frame only delays a move until the next one, and nothing has to be resent.
- Only the player to move can add a move, so the copies cannot split on
  moves. If both sides change the game at the same version (one resigns while
  the other moves), the finished game wins.
- The game stays in memory when you leave the app. If one POOM restarts, it
  gets the game back from the other POOM the next time both have CHESS LINK
  open.
- Frames are not encrypted: anyone nearby with the right tools can read the
  moves.

ESP-NOW only reaches POOMs within radio range. It does not travel over the
internet.
