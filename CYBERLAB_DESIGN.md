# POOM CyberLab — Design Document

_Status: design / architecture only (no implementation). Last updated: 2026-12-13._

CyberLab is an **entirely offline, menu-driven cybersecurity CTF game** for the POOM.
The player investigates an invented virtual network using realistic (simulated) Linux /
security commands, chosen from menus, to find hidden flags and complete missions. Every
command acts **only on the in-memory simulated world** — never on real networks, hosts or
systems. It is education disguised as a game.

This document is the living design spec. It deliberately contains **no engine code** — it
describes *what* to build and *why*, not the implementation.

---

## 1. Repo-grounded constraints (verified against the fork)

These reshape the design more than anything in the original concept:

| Finding | Where | Design impact |
|---|---|---|
| **Display is 128×64, 1-bit** | `modules/poom_arduboy_display/Arduboy2.h` (`WIDTH 128`, `HEIGHT 64`) | ~21 chars × 8 lines. A faithful `nmap`/`tcpdump`/`xxd` dump does **not** fit. The UI is the hardest problem, not the CPU. |
| **8 MB PSRAM, enabled** | `sdkconfig.esp32c5.ram_optimization` (`CONFIG_SPIRAM=y`, `USE_MALLOC`, BSS-external) | World-state is a **non-problem** — a whole mission graph lives in RAM. Keep scarce *internal* RAM for stacks/buffers. |
| **Flash is the binding constraint** | `partitions.csv` app = **3712 KB**; combined firmware builds at **~4% free** | Keep the component **lean in flash**, shared-component changes near zero, and push mission packs + help/debrief text to **SD**. |
| **ESP-NOW already exists** | `modules/poom_espnow` (+ `menu_wardrive_node.c` uses it) | Multiplayer transport is **reuse, not build**. |
| **Existing games to copy lifecycle from** | `poom_breakout`, `poom_wii`, `poom_game_store` | Reuse the game app pattern; study `poom_game_store` for SD-loaded content. |
| **CLI framework present** | `poom_cli` | Reference for the command/arg *registry* model (CyberLab is menu-driven, not typed). |

## 2. Assessment & challenged assumptions

The concept is strong and feasible. But the original proposal misplaces the difficulty.

- **The sim engine is the easy part** (rule-based handlers + PSRAM). The make-or-break
  parts are **(a) the 128×64 UX** and **(b) guaranteeing solvable, non-trivial procedural
  missions.**
- **Do not "generate then validate."** Random worlds validated after the fact yield mostly
  impossible or trivial missions. **Generate backward from the solution:** choose a skill
  chain, plant the winning path first, then grow the environment and red herrings around
  it. Solvability becomes guaranteed by construction.
- **"Realistic terminal output" fights the screen.** Lean on a structured **Notebook /
  Findings** view as the primary surface; raw output is secondary and scrollable. The
  notebook *is* the game, not a side feature.
- **"Procedural + multiple valid paths + guaranteed solvable + no trivial shortcuts" is
  too much for v1.** Start single-path; add alternate paths later.
- **Rule-based sims can teach wrong semantics.** Keep each command handler faithful to the
  real tool; let the debrief cite real-world behaviour.
- **Scope the MVP brutally** (§9). The proposal is a multi-phase vision.

## 3. Architecture (described, not coded)

- **Ground-truth world** (in PSRAM): a graph of hosts → services, a per-host filesystem
  tree, users/credentials, and free-form "facts", plus topology and the planted flag(s).
- **Knowledge overlay** (per player): what has been *discovered* so far. This single idea
  satisfies three of the proposal's UI rules at once — **menus only ever list discovered
  targets/files**, so the solution is never revealed through options and hidden data is
  never auto-exposed. Commands promote nodes from ground-truth into the overlay.
- **Command handlers**: a registry where each command is a self-contained rule that reads
  (world, knowledge, args) and produces output + any new discoveries + a result code.
  Reusable and testable off-device. Realistic failures (refused / timeout / denied /
  not-found / invalid-args / empty) emerge naturally from a handler checking real
  preconditions against world-state — they are not scripted.
- **One formatter** renders a handler's structured result either as terminal text or as a
  notebook entry.
- **Objectives** are predicates over the knowledge overlay (red-team: "flag discovered";
  blue-team: "compromised host identified").
- **Generator → Solver**: a template (skill dependency graph) is instantiated with random
  concrete values, the solution path is planted, noise is added, and a **headless solver**
  replays the intended chain through the real handlers to prove it's solvable with no
  unintended shortcut.

## 4. Procedural generation & solvability

- **Templates** define a *skill chain* as a dependency graph, e.g. `recon → find open
  port → enumerate service → read a file → decode → recover credential → access → flag`.
- **Backward instantiation**: fill each node with randomised concrete values (IPs,
  hostnames, ports, filenames, contents, encodings), wiring each step's output to be the
  next step's precondition. The path exists because it was built first.
- **Noise**: add red-herring hosts/files/services that are internally consistent but lead
  nowhere; density is a difficulty knob.
- **Validation** = the headless solver walks the planted graph, confirming each
  precondition is reachable from prior discoveries, and checks that no red herring or
  stray config creates a shortcut that skips intended nodes. Reject and re-roll on
  failure.
- Avoids the proposal's failure list (impossible / circular / missing-info / trivial
  shortcut) structurally rather than by luck.

## 5. Difficulty model

Difficulty = **reasoning depth, not size**. Generate to a target score across:
`chain length × branch factor × red-herring density × hint availability × output
realism (explained errors → raw output)`. Beginner = short chain, explained errors,
unlimited hints, little noise. Expert = long interdependent chain, raw output, minimal
briefing, heavy but consistent noise, optional time pressure.

## 6. UI / UX for 128×64

- **Command builder** (no typing): category → command → flags/args → target (from
  *discovered* items) → review assembled line → execute. Always show the equivalent
  real-world syntax so the player learns command construction.
- **Notebook / Findings**: the primary surface — discovered hosts, ports, services, creds,
  clues; the spine of play on a tiny screen.
- **Output pane**: scrollable, revisitable; command history, favourites, repeat-last.
- Respect existing POOM menu conventions; clean entry and exit back to the launcher.

## 7. Mission file format (data, not code)

Declarative, **versioned**, binary-compact (**CBOR or packed TLV**) for small transfer
size, cheap parsing and bounded RAM. One format serves **save / replay / export / SD
packs / ESP-NOW transfer**. Carries: format + engine version, seed/template id, the
instantiated world graph, objectives, scoring rules, and a reference to debrief text (large
text kept on SD to spare flash/RAM). On import: **data-only, resource-capped** (max hosts /
files / depth / total size), validated before load, unable to touch real device functions.

## 8. ESP-NOW multiplayer (reuse `poom_espnow`)

No continuous game-state sync. Flow: host generates a mission → serialises it → **fragments
with ACK + retry** (ESP-NOW is ~250 B/packet, so missions stay a few KB) → integrity hash →
**version-gate** (engine + format must match) → ready-check → **synchronised countdown** →
every device plays its identical copy **offline** → results exchanged at the end → winner +
comparative stats. Game types (speedrun, multi-flag, efficiency, time-attack, perfectionist,
marathon) are scoring variants over the same run. A cheap no-radio alternative for async
"community challenge": a **shareable seed code** reproduces the same mission between devices
on an identical firmware version.

## 9. Roadmap, MVP, deferred

- **MVP** (one standalone component, lean flash): single-player *Endless CTF*,
  Beginner/Intermediate, **one** skill-chain template, **~8 commands**
  (`help, ls, cd, cat, ping, nmap, grep, base64`), the world model + handler registry +
  knowledge overlay + Notebook, a seeded generator with the **backward-solver validator**,
  clean menu entry/exit. No multiplayer, no SD packs, no full procedural topology.
- **P2**: more templates/commands, the 4 difficulty tiers, Academy mode, educational
  debrief.
- **P3**: SD mission packs + import / export / custom missions (study `poom_game_store`).
- **P4**: ESP-NOW multiplayer — **Speedrun first**, then the other game types.
- **Deferred**: Live Lab (physical honeypot), >2 players, multi-path solutions,
  efficiency/time-attack scoring nuance.

## 10. Red *and* blue team

The same engine does **blue-team** missions for free: seed a world with synthetic logs / a
packet capture and make the objective *identification* ("which host is compromised", "find
the malicious indicator", "spot the exfil"). Same model, objective is identification rather
than access — widens replayability with no new engine.

## 11. Memory / storage / performance

- **Runtime state → PSRAM** (ample); keep internal RAM for task stacks and transient
  buffers. One game task; clean create/shutdown; return cleanly to the menu on exit.
- **Flash**: keep the component small; no large dependencies; minimal shared-component
  changes; no unnecessary sdkconfig edits (upstream review rules).
- **SD**: mission packs, saved missions, help/debrief text, persistent stats.
- Rule-based engine — **no AI model on-device**; all responses are deterministic from
  world-state.

## 12. Known technical limits / open questions

- 128×64 severely limits "terminal realism" — the Notebook-first UI is the mitigation.
- Flash headroom in the *combined* firmware is tight; CyberLab likely ships/upstreams as an
  independent, modestly-sized component rather than bundled into an already-full image.
- Backward-generation + solver is where most engineering effort (and correctness risk)
  lives; prototype it off-device first.
- Open: exact command set per difficulty; how faithfully to model protocols; whether
  Academy/Campaign/Endless are modes or configs of one engine (recommended: one engine,
  different configs).

---

_This is a design artifact only. Implementation of the engine is tracked separately and is
not part of this document._
