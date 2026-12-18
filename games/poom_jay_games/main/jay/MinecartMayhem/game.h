// MINECART MAYHEM: the track and the ride. The track is made up as the cart goes (the same every run, from one seed), gets
// harder the further you get (more holes, wider holes, and the specials: forks, stairs, a broken bridge), and ends out in
// the daylight at a buffer stop. (Kept apart from the drawing so it can be tested on a PC.)
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <math.h>

// ---------------------------------------------------------------- the start
// outside, the mine's doorway, then inside on the flat to the brink of the big drop (mash A all the way)
const int16_t X_ENT = 51;                  // the doorway
const int16_t X_DROP = 251;                // the brink: he hops in and down it goes
const uint8_t START_Y = 60;                // (rail heights go down the mine: bigger = further down)
const int16_t LEVEL_LEN = 900;             // it gets a little harder every this far (about every 10 seconds)
const uint8_t MAX_LEVEL = 12;
#ifndef EXIT_LEN
#define EXIT_LEN 7200
#endif
const uint32_t EXIT_ABS = X_DROP + EXIT_LEN;  // the way out the other side of the mountain (about a minute's ride)
const uint32_t TRACK_SEED = 2654435761u;  // (the same track every time, so times can be compared)
#ifndef RING
#define RING 256                           // the rail kept in memory: a bit behind the cart and a long way ahead
#endif
#ifndef REBASE
#define REBASE 4608                        // (now and then everything moves back this far, so the numbers stay small)
#endif

float cx, cy, vx, vy, lastRail;            // the cart (its wheels' bottom) and how fast
bool grounded, fell; uint8_t holdT;          // fell: rolled off the end of the rail without jumping (into the hole it goes)
float boost = 1; bool fast;                           // how much ground each bit of speed covers (1.125, or 1.8 with fast: A held)
float gvy;                                            // how fast the cart is going up or down along the rail (it leaves it over a crest)
uint8_t rh[RING], rl[RING];                // the rail's height at each pixel (0 = a hole), and a leg under it (bit 7; bit 6 = its cross beam's lean)
int16_t genX;                              // the track is made up to here
uint32_t distBase;                         // (how far everything has been moved back)
uint32_t rngS = 1;
uint8_t rnd(uint8_t n) { rngS ^= rngS << 13; rngS ^= rngS >> 17; rngS ^= rngS << 5; return n ? (uint8_t)((rngS >> 8) % n) : 0; }

uint8_t levelAt(int16_t x) {               // how hard it is here: 0 at the drop, up to 12
  int32_t d = (int32_t)distBase + x - X_DROP; if (d < 0) return 0;
  d /= LEVEL_LEN; return d > MAX_LEVEL ? MAX_LEVEL : (uint8_t)d;
}

const int16_t BUF_X = 500;                  // the buffer stop at the end of the track, this far past the way out
int16_t exitX() { return (int32_t)EXIT_ABS - (int32_t)distBase; }   // (where the way out is, now)
uint8_t railAt(int16_t x) { return x >= 0 && x < genX && x >= genX - RING ? rh[x & (RING - 1)] : 0; }
// the high road: now and then the track forks, up and down. A second rail runs level above it from x0 to x1 (y = 0: none),
// then stops: the cart drops off its end back down onto the track. Jump at the right moment (a big held jump) and the cart
// lands up on it (with diamonds along it); miss it and it carries on down below
struct Up { int16_t x0, x1; uint8_t y; } up; bool onUp;
struct Br { int16_t x0, x1; } br;           // the broken bridge (its rail ends are drawn snapped off)
uint8_t rAt(int16_t x) { return onUp && x >= up.x0 && x < up.x1 ? up.y : railAt(x); }   // the rail the cart is on

// ---------------------------------------------------------------- making the track
// a queue of pieces: flat rail, a smooth slope (eases in and out, so every bend is round), a hole, a sudden step up or down
// (only ever straight after a hole), and rattly rail
enum { K_FLAT, K_EASE, K_GAP, K_STEP, K_BUMPY };
struct Piece { uint8_t k, len; int8_t a; };
Piece pq[14]; uint8_t pqn, pqi, ppi, sp, holes;
float gy, gy0;
int16_t runStart, lastLeg; uint8_t legN; bool inRun;
void addP(uint8_t k, uint8_t len, int8_t a = 0) { pq[pqn++] = { k, len, a }; }

// diamonds hanging in the air to grab: over the holes (on the way across) and high over flat rail and hilltops (jump for those)
struct Nug { int16_t x, y; } nug[12];
uint8_t gold;                              // how many he's grabbed
bool endGem;                               // (the diamond by the buffer stop at the end: put in once)
void addNug(int16_t x, int16_t y) { for (uint8_t i = 0; i < 12; i++) if (!nug[i].y) { nug[i] = { x, y }; return; } }

void plan() {                              // what comes next: a bit of the ride, or trouble with a straight run up to it
  pqn = pqi = ppi = 0;
  uint8_t L = levelAt(genX);
  int16_t y = gy, x = genX;
  int32_t toExit = (int32_t)EXIT_ABS - (int32_t)(distBase + genX);
  if (toExit < 500) {                                                     // the run out: flat all the way, out into the daylight
    if (!endGem) { endGem = true; addNug(x + toExit + BUF_X - 8, y - 8); }   // (and a diamond right by the buffer stop: worth a second, if you dare run that far)
    addP(K_FLAT, 255); return;
  }
  int8_t nd = -22;                                                         // (where a hole's diamond hangs: over it, or, once, low, as a bait)
  auto hole = [&](uint8_t n) { addP(K_GAP, n); addNug(x + n / 2, y + nd); nd = -22; x += n; };   // (a diamond over each hole: grab it on the way across)
  static const uint16_t SPX[4] = { 2150, 3700, 4700, 5400 };              // the special bits, always in the same places
  if (sp < 4 && (int32_t)(distBase + genX) >= X_DROP + SPX[sp] && y < 160) {
    addP(K_FLAT, 120); x += 120;
    uint8_t w = sp++;
    if (w == 2) {                                                         // the broken bridge: five gaps in a row over the dark, a diamond over each
      br = { x, (int16_t)(x + 5 * 98) };
      for (uint8_t k = 0; k < 5; k++) { hole(18); addP(K_FLAT, 80); x += 80; }   // (the gaps 18 across, the bits of rail between 80: room to land and hop again)
    } else if (w != 1) {                                                  // the fork: the high road starts just past a gap, a little higher
      if (w == 0) { addP(K_EASE, 120, -16); addP(K_FLAT, 70); x += 190; y -= 16; }   // (the first one sits up on a rise)
      up = { (int16_t)(x + 40), (int16_t)(x + 380), (uint8_t)(y - 16) };
      for (uint8_t k = 0; k < 3; k++) addNug(x + 140 + k * 80, y - 28);    // (diamonds all along it)
      addP(K_EASE, 100, 50); x += 100; y += 50;                           // the low road drops away under it, with a hole to jump
      addP(K_FLAT, 100); x += 100; hole(28); addP(K_FLAT, 255); addP(K_FLAT, 255);   // (long enough to land on, dropping off the high road)
    } else for (uint8_t k = 0; k < 4; k++) {                              // the stairs: four jumps in a row, each up onto the next piece of rail
      addP(K_STEP, 0, -10); y -= 10; addP(K_FLAT, k < 3 ? 120 : 60); x += 120;   // (no gaps: each piece just sits higher, like stairs)
      if (k == 3) addNug(x - 40, y - 20);                                 // (and a diamond at the top)
    }
    return;
  }
  if (genX > X_DROP + 600 && toExit > 900 && rnd(100) < 30 + 5 * L) {
    uint8_t run = (L < 12 ? 110 - 6 * L : 38) + rnd(30); int8_t dy = 10 + rnd(26); if (dy > 225 - y) dy = 0;
    addP(K_EASE, run, dy); addP(K_FLAT, 22); x += run + 22; y += dy;   // (a run down to it, flattening out just before: time to see it coming)
    uint8_t kinds = L >= 6 ? 5 : L >= 4 ? 4 : L >= 2 ? 3 : L >= 1 ? 2 : 1;
    uint8_t w = 12 + rnd(3 + L) + L / 2; if (w > 28) w = 28;           // (holes get wider)
    if (!holes++) { hole(16); addP(K_STEP, 0, 18); addP(K_FLAT, 60); return; }   // the first hole: the rail past it is lower, so rolling off it just drops down onto that (a warning of what's to come)
    if (holes == 6) { nd = -4; hole(64); addP(K_FLAT, 60); return; }    // the bait: a wide pit, its diamond hanging low over the middle. A little hop
                                                                          // looks enough to grab it, and drops you in; only a big jump clears it
    switch (rnd(kinds)) {
      case 0: hole(w); break;                                             // a hole
      case 1: hole(12 + rnd(6 + L / 2)); addP(K_STEP, 0, y < 205 ? 10 + rnd(12) : -8); break;   // a hole with the rail lower after it
      case 2: hole(10 + rnd(3 + L / 3)); addP(K_STEP, 0, -(6 + rnd(5))); break;  // a hole and the rail higher: jump up onto it
      case 3: { uint8_t w2 = 12 + rnd(2 + L / 2), f = 72 - 2 * L + rnd(20); hole(w2); addP(K_FLAT, f); x += f; hole(w2); break; }   // two holes
      default: for (uint8_t k = 0; k < 3; k++) { hole(12 + rnd(5)); if (k < 2) { uint8_t f = 42 + rnd(12); addP(K_FLAT, f); x += f; } }   // broken track
    }
    addP(K_FLAT, 34 + rnd(20));                                           // (somewhere to land)
    return;
  }
  // the ride itself is mostly downhill, deeper and deeper into the mine: slopes and big drops that build speed, humps and
  // dips that the speed carries you over, and now and then a flat or rattly stretch where it slowly eases off
  uint8_t r = rnd(100);
  int16_t room = 232 - y; if (room < 30 && r < 40) r = 40 + rnd(60);   // (too deep for now: the track gets moved up soon)
  if (r < 30) { int8_t dy = 18 + rnd(36); if (dy > room) dy = room; uint8_t n = dy * 3 / 2 + rnd(dy); addP(K_EASE, n, dy);   // a downhill
                if (dy & 1) addNug(x + n / 2, y + dy / 2 - 34); }   // (some with one hung over the middle of the slope: hop for it)
  else if (r < 40) { int8_t dy = 60 + rnd(50); if (dy > room) dy = room; addP(K_EASE, dy + dy / 2 + rnd(dy / 2), dy); if (rnd(2)) addNug(x + 14, y - 30); }   // (jump off the lip for this one)        // a big drop
  else if (r < 60) { int8_t h = 6 + rnd(10); uint8_t half = 30 + rnd(30); if (half < h * 3) half = h * 3;   // a hump: up and over
                     addP(K_EASE, half, -h); addP(K_EASE, half, h); if (rnd(2)) addNug(x + half, y - h - 28); }
  else if (r < 75) { int8_t d = 8 + rnd(14); if (d > room) d = room; uint8_t half = 35 + rnd(35); if (half < d * 2) half = d * 2;   // a dip: down and back up
                     addP(K_EASE, half, d); addP(K_EASE, half, -d);
                     addNug(x + half, y + d - 36); }                       // (and one over the bottom of it: hop for it)
  else if (r < 90 || L < 1) { uint8_t n = 40 + rnd(40); addP(K_FLAT, n);                                // a flat
                     if (rnd(2)) for (uint8_t k = 0; k < 3; k++) addNug(x + n / 2 - 10 + k * 10, y - 28);
                     else addNug(x + n / 2, y - 44); }                    // (or one up high: a big jump for it)
  else addP(K_BUMPY, 50 + rnd(50));
}

uint8_t genPix() {                          // the next pixel of track
  for (;;) {
    if (pqi >= pqn) plan();
    Piece& p = pq[pqi];
    if (p.k == K_STEP) { gy += p.a; pqi++; continue; }
    if (ppi == 0) gy0 = gy;
    uint8_t h;
    if (p.k == K_FLAT) h = gy + 0.5f;
    else if (p.k == K_EASE) { float t = (ppi + 1) / (float)p.len; gy = gy0 + p.a * t * t * (3 - 2 * t); h = gy + 0.5f; }
    else if (p.k == K_GAP) h = 0;
    else h = (uint8_t)(gy + 0.5f) + ((ppi / 6) & 1);
    if (++ppi >= p.len) { ppi = 0; pqi++; }
    return h;
  }
}

int16_t yMoved;                            // (how far up everything has been moved, for the far-off cave behind: it mustn't jump)
const uint8_t VS = 64;
void vShift() {                            // deep down: move everything up (the track in memory, the cart, the nuggets) so the heights stay in a byte
  int16_t a = genX - 256; if (a < 0) a = 0;
  for (int16_t x = a; x < genX; x++) { uint8_t h = rh[x & (RING - 1)]; if (h && h < VS + 10) return; }   // (not if any rail is still high up)
  if (up.y && up.x1 > a) { if (up.y < VS + 10) return; up.y -= VS; }
#ifdef SHIFT_SPAN
  a = genX - SHIFT_SPAN; if (a < 0) a = 0;                 // (the PC tester keeps more track)
#endif
  for (int16_t x = a; x < genX; x++) { uint8_t& h = rh[x & (RING - 1)]; if (h > VS) h -= VS; }
  gy -= VS; gy0 -= VS; cy -= VS; lastRail -= VS; yMoved += VS;
  for (uint8_t i = 0; i < 12; i++) if (nug[i].y) nug[i].y -= VS;
}
void setLeg(int16_t x) { rl[x & (RING - 1)] = 0x80 | (legN++ & 1 ? 0x40 : 0); lastLeg = x; }
void genTo(int16_t x) {                    // make the track up to x. Every piece of rail past the brink stands on legs: one near
  if (x > exitX() + BUF_X + 8) x = exitX() + BUF_X + 8;   // (nothing past the end of the track: making more would wipe the rail behind, kept in the same ring)
  while (genX < x) {                       // each end and more between, never more than 30 apart
    uint8_t h = genPix(); int16_t g = genX;
    if (g > exitX() + BUF_X + 4) h = 0;    // (the track ends just past the buffer stop, outside)
    rh[g & (RING - 1)] = h; rl[g & (RING - 1)] = 0;
    if (g == X_DROP + 70 && !distBase) addNug(g, h - 8);   // (a diamond on the rail just over the brink: the first one's free)
    if (h) {
      if (!inRun) { inRun = true; runStart = g; }
      int16_t ls = runStart > X_DROP ? runStart : X_DROP;
      if (g < exitX() - 3 && (g == ls + 2 || (g > ls + 2 && g - lastLeg >= 30))) setLeg(g);   // (none outside)
    } else if (inRun) {                    // a hole starts: a leg near the end of the rail before it
      inRun = false;
      int16_t e = g - 3, ls = runStart > X_DROP ? runStart : X_DROP;
      if (e >= X_DROP) {
        if (lastLeg >= ls && lastLeg < e) {
          if (e - lastLeg >= 8) setLeg(e);
          else { uint8_t b = rl[lastLeg & (RING - 1)]; rl[lastLeg & (RING - 1)] = 0; rl[e & (RING - 1)] = b; lastLeg = e; }
        } else if (lastLeg < ls) setLeg((ls + g - 1) / 2);
      }
    }
    genX++;
    if (gy > 160) vShift();
  }
}

void newTrack(uint32_t seed) {
  rngS = seed ? seed : 1; distBase = 0; fell = false; genX = 0; pqn = pqi = ppi = 0; gy = START_Y; inRun = false; lastLeg = -100; legN = 0; yMoved = 0; gold = 0; up.y = 0; onUp = false; sp = 0; holes = 0; br = { 0, 0 };
  for (uint8_t i = 0; i < 12; i++) nug[i].y = 0;
  addP(K_FLAT, X_DROP); addP(K_EASE, 210, 122); addP(K_FLAT, 220);   // the push, the big drop, a long calm run
  endGem = false;
}

// ---------------------------------------------------------------- the ride
enum { EV_JUMP = 1, EV_LAND = 2, EV_CRASH = 4, EV_CLACK = 8, EV_REBASE = 16, EV_GOLD = 32 };

float topSpeed() { return 2.1f + 0.07f * levelAt(cx); }      // (the brakes hold it to this: a bit quicker the further you go)

bool smooth(float a, float b) {            // does the rail run on without a break from a to b? (then a steep slope is followed, not fallen off)
  for (int16_t x = (int16_t)a + 1; x <= (int16_t)b; x++) { uint8_t p = rAt(x - 1), q = rAt(x); if (!p || !q || abs((int16_t)q - p) > 2) return false; }
  return true;
}

#ifndef CREST_V
#define CREST_V 3.3f
#define CREST_D 1.6f
#define CREST_G 0.35f
#endif
uint8_t rideStep(bool bHeld, bool bJust) {  // one frame of riding. B jumps: tap for a hop, hold for a higher, longer jump
  boost += ((fast ? 1.8f : 1.125f) - boost) * 0.04f;    // (over the brink it picks up to its ride speed; holding A, he tucks down and it goes 60% faster)
  uint8_t ev = 0;
  genTo((int16_t)cx + 170);
  if ((grounded || holdT == 255) && bJust) { grounded = false; fell = false; vy = -1.725f; holdT = 0; ev |= EV_JUMP; }   // (off a crest, B still jumps: the little air there never eats a press)
  if (grounded) {
    uint8_t ra = rAt(cx + 3), rb = rAt(cx - 3); int8_t slope = ra && rb ? (int8_t)ra - (int8_t)rb : 0;   // (+: downhill)
    vx += slope * 0.0169f;                                  // (gravity: downhill builds speed, uphill bleeds it, the same as in a jump)
    vx -= 0.0015f;                                          // (and the wheels drag a little)
    float top = topSpeed(); if (vx < 1.0f && cx < exitX()) vx = 1.0f; if (vx > top) vx += (top - vx) * 0.2f;   // (never slower than a crawl in the mine; outside, he can stop it)
    float nx = cx + vx * boost; uint8_t r = rAt(nx);
    if (!r) { grounded = false; fell = true; vy = 0.5f; }   // off the end of the rail without jumping: down into the hole
    else if (r < cy - 3) { cx = nx - vx * boost; return ev | EV_CRASH; }   // rail suddenly higher: into the wall
    else if (r > cy + 3 && !smooth(cx, nx)) { grounded = false; fell = false; vy = 0; }   // a sudden drop: falls to the rail below
    else if (fast && nx - cx > CREST_V && r > cy + gvy + CREST_D) { grounded = false; fell = false; vy = gvy; holdT = 255; }   // (tucked in and flying: over a crest the rail drops away faster than it can follow, and it takes off a little)
    else { gvy = (r - cy + gvy) * 0.5f; cy = r; lastRail = cy; if ((int16_t)nx / 24 != (int16_t)cx / 24) ev |= EV_CLACK; }   // (clack over each rail joint)
    cx = nx;
  }
  if (!grounded) {
    float py = cy; bool hold = bHeld && holdT < 20; if (holdT < 255) holdT++;   // (holding counts for the first third of a second)
    vy += holdT == 255 ? CREST_G : vy < 0 ? (hold ? 0.0675f : 0.169f) : 0.0956f; cy += vy; cx += vx * boost;   // (off a crest it comes back down quicker: a little air, not a jump)
    uint8_t u = up.y && cx >= up.x0 && cx < up.x1 ? up.y : 0;
    if (u && vy < 0 && py >= u + 14 && cy < u + 14) { cy = u + 14; vy = 0; }   // (jumped from under it: the cart bumps the high road and drops back)
    if (u && py <= u && cy >= u) { cy = u; lastRail = cy; gvy = vy; vy = 0; grounded = true; onUp = true; fell = false; return ev | EV_LAND; }   // (onto the high road)
    onUp = false; uint8_t r = railAt(cx);
    // down onto a rail: it lands (on a hill or a slope too). Coming at the end of a rail from below (the far edge of a hole,
    // or the face of a step up you didn't clear) is a crash
    if (r && cy >= r) {
      if ((!fell || r > lastRail + 3) && (smooth(cx - vx * boost, cx) || py <= r + 1))   // (rolling off into a hole with lower rail past it: it drops down onto that)
      { cy = r; lastRail = cy; gvy = vy; vy = 0; grounded = true; ev |= EV_LAND; }
      else return ev | EV_CRASH;
    }
    if (!r && cy > lastRail + 60) return ev | EV_CRASH;     // down a hole (with rail below, he's just flying a long way down: off a hilltop, say)
  }
  for (uint8_t i = 0; i < 12; i++) {                        // grab a nugget: anywhere on the cart or the miner's head
    Nug& n = nug[i]; if (!n.y) continue;
    if (n.x < cx - 120) { n.y = 0; continue; }
    if (n.x > cx - 9 && n.x < cx + 9 && n.y > cy - 26 && n.y < cy + 4) { n.y = 0; gold++; ev |= EV_GOLD; }
  }
  if (cx > REBASE + 2400) {                                 // (move everything back: the rail in memory stays where it is)
    cx -= REBASE; genX -= REBASE; lastLeg -= REBASE; runStart -= REBASE; distBase += REBASE; ev |= EV_REBASE;
    for (uint8_t i = 0; i < 12; i++) nug[i].x -= REBASE; up.x0 -= REBASE; up.x1 -= REBASE; br.x0 -= REBASE; br.x1 -= REBASE;
  }
  return ev;
}
