// CRYPTID CAM - a cryptid photo safari for the Arduboy FX (by jaychugstein, Nov 2026)
// Agent Sculder of the FBI sends you on three cases, each somewhere new that wraps all the way round: the pine woods
// (Bigfoot, and a UFO flying over), a lake (Nessie, and Mothman haunting the shore) and the UFO's crash site (its alien
// pilot). Move the viewfinder with the arrows (push it against the edge of the screen to look round), press B to take a
// photo: 3 photos for the first case, 2 for the second, 1 for the last. Then each one is shown back to you and scored by
// how much of the cryptid it caught: 10 points for every 1% of it (behind a tree is nothing, all of it is 1000). To crack
// a case you need at least half of every cryptid in it on film; miss one and the case is closed.
#include <Arduboy2.h>
#include <ArduboyTones.h>
#include <ArduboyFX.h>
#include "fxdata.h"                                        // (the pictures and Sculder's words, on the FX chip)
#include "art.h"                                           // (the masks of what hides, or gets photographed)

Arduboy2Base ab;
ArduboyTones snd(ab.audio.enabled);
// sounds of the woods, heard only when it's on the screen (and nothing else is playing)
const uint16_t SPLASH[] PROGMEM = { 900, 20, 600, 20, 400, 30, 250, 40, TONES_END };
const uint16_t ROAR[] PROGMEM = { 110, 60, 90, 80, 120, 60, 80, 120, TONES_END };
const uint16_t FLEE[] PROGMEM = { 300, 25, 500, 25, 800, 30, TONES_END };
const uint16_t CHIRP[] PROGMEM = { 2600, 25, 0, 30, 3000, 25, TONES_END };
const uint16_t ZING[] PROGMEM = { 2400, 30, 1800, 30, 1200, 40, TONES_END };
const uint16_t TUNE[] PROGMEM = { 587, 350, 698, 350, 659, 175, 523, 175, 587, 575, 0, 115, 440, 350, 523, 350, 494, 175, 392, 175, 440, 700, 0, 450, TONES_END };   // the title's spooky tune (it loops)
const uint16_t SHUTTER[] PROGMEM = { 3200, 5, 0, 25, 1700, 9, 0, 70,          // the shutter: click, clack,
  210, 22, 180, 22, 210, 22, 180, 22, 230, 30, TONES_END };            //   then the film winding on

// ---------------------------------------------------------------------------------------------------- the world
const int16_t W = 768;                                    // the world is 6 screens wide and wraps round
const uint8_t FLOOR = 60, SURF = 51;                      // the forest floor (Bigfoot's feet) and the lake's surface
// The three cases. Each is its own place, 6 screens wide: where its lake, wrecked saucer, Sculder's hole (in the open,
// clear of everything), pine trees and boulders are.
enum { BIGFOOT, NESSIE, MOTHMAN, ALIEN, UFO, NCRYPT };
struct Place { uint8_t who; int16_t lake0, lake1, ship, hole; uint8_t ntree, nrock; int16_t tree[11], rock[5]; uint8_t ncloud; int16_t cloudX[7]; uint8_t cloudY[7]; int16_t moon; };
const Place PLACES[3] PROGMEM = {
  { 1 << BIGFOOT | 1 << UFO, 0, 0, -999, 375, 11, 0, { 18, 80, 146, 208, 274, 340, 410, 470, 536, 604, 680 }, {},
    7, { 40, 150, 252, 330, 460, 560, 690 }, { 12, 9, 14, 10, 11, 13, 9 }, 150 },   // the pine woods: a cloudy night
  { 1 << NESSIE | 1 << MOTHMAN, 150, 650, -999, 115, 5, 0, { 20, 84, 146, 676, 738 }, {},
    5, { 100, 230, 400, 560, 700 }, { 8, 13, 10, 9, 12 }, 280 },                                                  // the lake: a few clouds, the moon over the water
  { 1 << ALIEN, 0, 0, 384, 470, 4, 5, { 190, 320, 600, 735 }, { 70, 130, 270, 520, 680 },
    3, { 90, 330, 610 }, { 11, 14, 9 }, 40 } };                                                                   // the crash site: cacti (its "trees"), a clear desert sky
Place pl;                                                 // (the case being played, copied out of PROGMEM)
uint8_t lv;                                               // which case: 0, 1, 2
uint8_t extra;                                            // (1 once you've caught Sculder this case: a spare photo)
uint8_t film() { return 3 - lv + extra; }
#define LAKE0 pl.lake0
#define LAKE1 pl.lake1
#define TREE_X pl.tree
#define NTREE pl.ntree
#define SHIP_X pl.ship
const uint8_t TREE_TOP = 20;
// A pine tree is three tiers of branches, each wider than the one above, and a bush round its foot (its picture, TREE, is
// made by art/make_art.py). Whatever is behind the solid part of a picture is hidden: the same picture is drawn and hides.
#define CLOUD_X pl.cloudX                                 // (the clouds in the sky, and the moon, are each case's own too)
#define CLOUD_Y pl.cloudY
#define NCLOUD pl.ncloud
const uint8_t SHIP_Y = FLOOR - 20;                        //   (the saucer's picture is 56x26, its top here, its bottom buried)
const uint8_t FW = 40, FH = 28;                           // the photo frame
const uint8_t FILM = 3;                                   // the most photos a case starts with (3, then 2, then 1: see film())

bool pix(const uint8_t* bm, uint8_t w, uint8_t x, uint8_t y) { return pgm_read_byte(bm + (y >> 3) * w + x) >> (y & 7) & 1; }
int16_t wd(int16_t a) { while (a < -W / 2) a += W; while (a >= W / 2) a -= W; return a; }   // a distance round the world, -384..383
int16_t wrap(int16_t a) { while (a < 0) a += W; while (a >= W) a -= W; return a; }          // (no dividing: it's slow)
const uint8_t POND[] PROGMEM = { 0, 2, 3, 3, 4, 4, 4, 5, 5, 5, 5, 5, 5, 6, 6, 6, 6, 6, 6, 6 };   // (how deep the pond's oval is near its ends)
bool inLake(int16_t wx) { wx = wrap(wx); return wx >= LAKE0 && wx < LAKE1; }
bool has(uint8_t i) { return pl.who >> i & 1; }        // is this cryptid in this case?

bool behind(const uint8_t* mask, uint8_t w, uint8_t h, int16_t dx, int16_t dy) {   // is (dx, dy) on the solid part of a picture?
  return dx >= 0 && dx < w && dy >= 0 && dy < h && pix(mask, w, dx, dy);
}
bool inPine(int16_t wx, int16_t wy) {                     // the pine trees (cacti at the crash site) are solid: anything behind them is hidden
  for (uint8_t i = 0; i < NTREE; i++)
    if (lv == 2 ? behind(CACTUS_MASK, 27, 42, wd(wx - TREE_X[i]) + 13, wy - 20) : behind(TREE_MASK, 33, 43, wd(wx - TREE_X[i]) + 16, wy - TREE_TOP + 1)) return true;
  return false;
}
bool inCloud(int16_t wx, int16_t wy) {                    // each cloud is three round puffs
  for (uint8_t i = 0; i < NCLOUD; i++) if (behind(CLOUD_MASK, 43, 24, wd(wx - CLOUD_X[i]) + 21, wy - CLOUD_Y[i] + 12)) return true;
  return false;
}
bool inShip(int16_t wx, int16_t wy) {                     // the wrecked saucer and the boulders are solid too
  if (SHIP_X >= 0 && behind(SHIP_MASK, 58, 28, wd(wx - SHIP_X) + 29, wy - SHIP_Y + 1)) return true;
  for (uint8_t i = 0; i < pl.nrock; i++) if (behind(ROCK_MASK, 35, 22, wd(wx - pl.rock[i]) + 17, wy - FLOOR + 17)) return true;
  return false;
}
// smoke from the wreck: 8 puffs, a new one every 28 frames, each rising, drifting and swelling for 224 frames. Where each
// one is depends only on the time, so it needs no memory, and a photo redraws it from its time alone. Puff k: where its
// middle is and how big it is; it's solid, so it hides what's behind it.
uint16_t tick;
uint8_t hash(int16_t x) { uint16_t h = x * 40503u; return h >> 8 ^ h; }
uint8_t puff(uint8_t k, int16_t& x, int8_t& y) {          // (r: 0 to 4, a disc of radius r)
  uint16_t t = tick + k * 28; uint8_t a = t % 224;
  x = SHIP_X - 23 + hash(t / 224 * 8 + k) % 3 + a / 16; y = 45 - a / 8; return a / 50;   // (from a hole in the hull's raised left side)
}
bool inSmoke(int16_t wx, int16_t wy) {
  if (SHIP_X < 0) return false;
  for (uint8_t k = 0; k < 8; k++) { int16_t x; int8_t y; uint8_t r = puff(k, x, y); int16_t dx = wd(wx - x), dy = wy - y; if (dx * dx + dy * dy <= r * r + r) return true; }
  return false;
}
bool hidden(int16_t wx, int16_t wy) { return inPine(wx, wy) || inCloud(wx, wy) || (inLake(wx) && wy >= SURF) || inShip(wx, wy) || inSmoke(wx, wy); }

// ---------------------------------------------------------------------------------------------------- the cryptids
// (positions are in 16ths of a pixel, and speeds in 16ths of a pixel a frame: whole numbers, so no slow, big floating point)
struct Cryptid { int16_t x, y, tx, ty; uint8_t sp, st; uint16_t t; uint8_t nerve; bool left; };
Cryptid cr[NCRYPT];
uint8_t nesRise;                                          // how far Nessie is out of the water (0 under, 15 right up)
uint8_t splash; int16_t splX;                              // a splash, as she comes up or dives
bool flip;                                                // (set by box(): the picture is mirrored, to face the other way)
uint24_t boxA; uint8_t boxF;                              // (and which picture it is on the FX chip, and which frame)
uint16_t still;                                           // how long the camera's been held still: the cryptids get bolder
bool calm() { return still > 90; }                        //   after a second and a half
enum { GO, WAIT, RISE, UP, SINK, ACT };                  // what a cryptid is doing (ACT: Bigfoot roars, the alien waves, Mothman perches, the UFO beams down)
int16_t camX;                                             // the world x at the left of the screen
int8_t fx = 44, fy = 18;                                  // the photo frame on the screen
struct Extra { int16_t x, y; int8_t dir; uint16_t t; };
Extra bird, star;                                          // (t counts down to the next one while it's away; dir 0 means away)

// where each cryptid's picture is in the world, its size and which picture it is right now
void box(uint8_t i, int16_t& x, int16_t& y, uint8_t& w, uint8_t& h, const uint8_t*& mask) {
  // (every picture has a pixel of black edge all round it, which counts as part of it)
  Cryptid& c = cr[i]; bool f; flip = false;
  if (i == BIGFOOT) {                                     // walking side on (stride, passing, other stride, passing), roaring, or standing
    x = (c.x >> 4) - 9; y = FLOOR - 22; w = 18; h = 24;
    if (c.st == GO) {
      static const uint8_t WI[] PROGMEM = { 1, 3, 4, 3 }; static const uint8_t* const WM[] PROGMEM = { BIGFOOT1_MASK, BIGFOOT3_MASK, BIGFOOT4_MASK, BIGFOOT3_MASK };
      uint8_t k = tick / 8 & 3; flip = c.left; boxF = pgm_read_byte(WI + k) + (flip ? 5 : 0); mask = (const uint8_t*)pgm_read_ptr(WM + k);
      if (k & 1) y--;                                       // (he rises a little as his legs pass)
    }
    else if (c.st == ACT && (tick / 16 & 1)) { boxF = 2; mask = BIGFOOT2_MASK; }
    else { boxF = 0; mask = BIGFOOT0_MASK; }
    boxA = FX_BIGFOOT;
  } else if (i == MOTHMAN) {                              // flapping, or perched with his wings wrapped round him
    x = (c.x >> 4) - 13; y = (c.y >> 4) - 1; w = 27; h = 18;
    boxA = FX_MOTH; if (c.st == ACT) { boxF = 2; mask = MOTH2_MASK; } else { f = tick / 6 & 1; boxF = f; mask = f ? MOTH1_MASK : MOTH0_MASK; }
  } else if (i == ALIEN) {                                // walking, waving, or standing
    x = (c.x >> 4) - 8; y = FLOOR - 17; w = 16; h = 19;
    boxA = FX_ALIEN;
    if (c.st == GO && (tick / 6 & 1)) { boxF = 1; mask = ALIEN1_MASK; }
    else if (c.st == ACT && (tick / 12 & 1)) { boxF = 2; mask = ALIEN2_MASK; }
    else { boxF = 0; mask = ALIEN0_MASK; }
  } else if (i == UFO) {                                  // flying, its rim lights chasing round
    x = (c.x >> 4) - 15; y = (c.y >> 4) - 1; w = 30; h = 13; f = tick / 5 & 1; boxA = FX_UFO; boxF = f; mask = f ? UFO1_MASK : UFO0_MASK;
  } else { x = (c.x >> 4) - 8; y = SURF - nesRise; w = 16; h = 18; mask = NESSIE_P_MASK; flip = !c.left; boxA = FX_NESSIE; boxF = flip; }
}

// is the photo frame over this cryptid?
bool watched(uint8_t i) {
  int16_t x, y; uint8_t w, h; const uint8_t *m; box(i, x, y, w, h, m);
  int16_t dx = wd(x - (camX + fx));
  return dx > -(int16_t)w && dx < FW && y + h > fy && y < fy + FH;
}
// how much of it you can see right now: 0 to 100 percent, in the frame (or anywhere, if frame is false) and not hidden
uint8_t seen(uint8_t i, bool frame, uint8_t st = 1) {   // (st 2 looks at every other pixel: quicker)
  if (i == NESSIE && nesRise == 0) return 0;
  int16_t x, y; uint8_t w, h; const uint8_t *m; box(i, x, y, w, h, m);
  uint16_t all = 0, vis = 0;
  for (uint8_t py = 0; py < h; py += st) for (uint8_t px = 0; px < w; px += st) {
    if (!pix(m, w, flip ? w - 1 - px : px, py)) continue;
    if (i == NESSIE && py >= 15) continue;               // (Nessie's lowest part is always under water: right up, she's 100)
    all++; int16_t wx = x + px, wy = y + py;
    if (hidden(wx, wy)) continue;
    if (frame) { int16_t dx = wd(wx - (camX + fx)); if (dx < 0 || dx >= FW || wy < fy || wy >= fy + FH) continue; }
    vis++;
  }
  uint16_t p = all ? vis * 100UL / all : 0; return p > 100 ? 100 : p;
}

int16_t nearestTree(int16_t x, int16_t not_) {
  int16_t best = TREE_X[0], bd = 999;
  for (uint8_t i = 0; i < NTREE; i++) { int16_t d = abs(wd(TREE_X[i] - (int16_t)x)); if (TREE_X[i] != not_ && d < bd) { bd = d; best = TREE_X[i]; } }
  return best;
}
uint8_t nearestCloud(int16_t x) {
  uint8_t best = 0; int16_t bd = 999;
  for (uint8_t i = 0; i < NCLOUD; i++) { int16_t d = abs(wd(CLOUD_X[i] - (int16_t)x)); if (d < bd) { bd = d; best = i; } }
  return best;
}
bool behindTree(int16_t x) { for (uint8_t i = 0; i < NTREE; i++) if (abs(wd((int16_t)x - TREE_X[i])) <= 1) return true; return false; }
int16_t sx(int16_t wx);
void sfx(int16_t wx, const uint16_t* t) { int16_t s = sx(wx); if (s > -8 && s < 136 && !snd.playing()) snd.tones(t); }
void goTo(Cryptid& c, int16_t tx, int16_t ty, uint8_t sp) { c.tx = wrap(tx) << 4; c.ty = ty << 4; c.sp = sp; c.st = GO; }
int16_t wd16(int16_t a) { if (a < -W * 8) a += W * 16; else if (a >= W * 8) a -= W * 16; return a; }   // wd(), in 16ths
// move x toward tx the short way round the world
bool step(int16_t& x, int16_t tx, uint8_t sp) {
  int16_t d = wd16(tx - x);
  if (abs(d) <= sp) { x = tx; return true; }
  x += d > 0 ? sp : -sp; if (x < 0) x += W * 16; else if (x >= W * 16) x -= W * 16; return false;
}

void updateBigfoot() {
  Cryptid& b = cr[BIGFOOT];
  bool c = calm();
  if (watched(BIGFOOT) && !behindTree(b.x >> 4)) { if (!c || tick & 1) b.nerve++; } else if (b.nerve) b.nerve--;   // (held still, you spook him half as fast)
  if (b.nerve > 38 && b.sp < 16) { goTo(b, nearestTree(b.x >> 4, behindTree(b.x >> 4) ? nearestTree(b.x >> 4, -1) : -1), 0, 25); b.nerve = 0; sfx(b.x >> 4, FLEE); }   // spooked: run for the nearest tree
  if (b.st == GO) { b.left = wd16(b.tx - b.x) < 0; if (step(b.x, b.tx, b.sp)) { b.st = !behindTree(b.x >> 4) && random(2) ? ACT : WAIT; if (b.st == ACT && seen(BIGFOOT, false, 2) > 90) sfx(b.x >> 4, ROAR); b.t = behindTree(b.x >> 4) ? random(70, 150) : random(55, 120); b.sp = 0; } }   // (out in the open he may roar: heard only when he's right out in the open)
  else if ((c && b.t > 1 && behindTree(b.x >> 4) && b.t--), --b.t == 0) {   // (held still, he comes out of hiding sooner,
    uint8_t r = random(c ? 3 : 4);                                         //  and doesn't go back to a tree)
    if (behindTree(b.x >> 4) && r < 2) goTo(b, (b.x >> 4) + (random(2) ? 11 : -11), 0, 5);       // peek out from behind the tree
    else if (r < 3) goTo(b, (b.x >> 4) + random(-110, 110), 0, random(3) ? 7 : 16);          // wander off into the open (or run)
    else goTo(b, TREE_X[random(NTREE)], 0, 7);                                         // stroll to a tree
  }
}
void updateMothman() {
  Cryptid& m = cr[MOTHMAN];
  static uint8_t vis; if (!(tick & 3)) vis = seen(MOTHMAN, false, 2);   // (how much of him shows: worked out every 4th frame, it's slow)
  bool c = calm();
  if (watched(MOTHMAN) && vis > 30) { if (!c || tick & 1) m.nerve++; } else if (m.nerve) m.nerve--;
  if (m.nerve > 28 && m.sp < 16) { uint8_t k = nearestCloud(m.x >> 4); goTo(m, CLOUD_X[k], CLOUD_Y[k] - 8, 26); m.nerve = 0; sfx(m.x >> 4, FLEE); }   // spooked: dart behind a cloud
  if (m.st == GO) {
    m.left = wd16(m.tx - m.x) < 0;
    bool ax = step(m.x, m.tx, m.sp); int16_t dy = m.ty - m.y, v = m.sp * 5 >> 3; m.y += dy > m.sp ? v : dy < -m.sp ? -v : dy;
    if (ax && abs(m.ty - m.y) < 16) { bool perch = m.ty == (TREE_TOP - 16) << 4 && behindTree(m.x >> 4); m.st = perch ? ACT : WAIT; m.t = perch ? random(120, 260) : random(66, 143); m.sp = 0; }
  } else {
    if (m.st == WAIT) m.y += (tick >> 4 & 1) ? 1 : -1;   // (hovering)
    if ((c && m.t > 1 && inCloud(m.x >> 4, (m.y >> 4) + 8) && m.t--), --m.t == 0) {
      uint8_t r = random(c ? 1 : 0, 8);                     // (held still, he won't go and hide in a cloud)
      if (r == 0) { uint8_t k = random(NCLOUD); goTo(m, CLOUD_X[k], CLOUD_Y[k] - 8, 11); }    // into a cloud
      else if (r < 3) goTo(m, nearestTree(camX + random(-60, 190), -1), TREE_TOP - 16, 13);  // to perch on a treetop (near where you're looking)
      else if (r < 5) goTo(m, (m.x >> 4) + random(-90, 90), random(24, 29), 21);                      // a swoop down low over the woods
      else goTo(m, camX + random(-60, 190), random(2, 20), 11);
    }
  }
}
void updateNessie() {
  Cryptid& n = cr[NESSIE];
  bool c = calm();
  if (n.st == UP && watched(NESSIE)) { if (!c || tick & 1) n.nerve++; } else if (n.nerve) n.nerve--;
  switch (n.st) {
    case WAIT: if (c && n.t > 1) n.t--; if (--n.t == 0) {   // (held still, she comes up sooner)
                n.st = RISE; splash = 24; splX = n.x >> 4; sfx(splX, SPLASH); } break;   // under the water (then up she comes, with a splash)
    case RISE: if (tick % 3 == 0 && ++nesRise >= 15) { n.st = UP; n.t = random(80, 170); } break;
    case UP:
      nesRise = 15 - (tick >> 5 & 1);                       // (bobbing)
      n.x += (n.left ? -1 : 1) * (n.t & 64 ? 6 : 2);
      // she swims till she's near the far end, then dives (her humps trail 40 pixels behind her: she never turns, so
      // they never jump round, and they stay in the water)
      if (--n.t == 0 || n.nerve > 32 || (n.left ? n.x < (LAKE0 + 30) * 16 : n.x > (LAKE1 - 30) * 16)) { n.st = SINK; n.nerve = 0; splash = 24; splX = n.x >> 4; sfx(splX, SPLASH); }   // stared at too long: she dives
      break;
    case SINK: if (tick % 2 == 0 && nesRise && --nesRise == 0) { n.st = WAIT; n.t = random(110, 240); n.x = (int16_t)random(LAKE0 + 70, LAKE1 - 70) << 4; n.left = random(2); } break;   // (up somewhere else, room to swim either way)
  }
}

// where each starts: hidden, off the screen, so nothing starts in view (Bigfoot behind a pine, Mothman and the UFO in far
// clouds, Nessie under the far end of the lake, the alien behind its saucer), and how long till it first moves
const Cryptid START[NCRYPT] PROGMEM = { { 146 * 16, 0, 0, 0, 0, WAIT, 120, 0, false }, { 570 * 16, 0, 0, 0, 0, WAIT, 400, 0, true },
  { 560 * 16, 1 * 16, 0, 0, 0, WAIT, 400, 0, false }, { 387 * 16, 0, 0, 0, 0, WAIT, 240, 0, false }, { 460 * 16, 7 * 16, 0, 0, 0, WAIT, 400, 0, false } };
void resetCryptids() {
  memcpy_P(&pl, PLACES + lv, sizeof pl); memcpy_P(cr, START, sizeof cr);
  nesRise = 0; splash = 0; still = 0; bird.dir = 0; bird.t = 240; star.dir = 0; star.t = 700;
}
// the alien: hides behind its ship or a boulder, sneaks out to look around, scurries back if it's watched
int16_t spot(uint8_t i) { return i ? pl.rock[i - 1] : SHIP_X + 3; }   // (its hiding places: the ship, then the boulders; a cactus is too thin to hide it)
uint8_t nspot() { return pl.nrock + 1; }
bool alienHid(int16_t x) { for (uint8_t i = 0; i < nspot(); i++) if (abs(wd((int16_t)x - spot(i))) <= 1) return true; return false; }
int16_t nearSpot(int16_t x) { int16_t b = spot(0); for (uint8_t i = 1; i < nspot(); i++) if (abs(wd(x - spot(i))) < abs(wd(x - b))) b = spot(i); return b; }
void updateAlien() {
  Cryptid& a = cr[ALIEN];
  bool c = calm();
  if (watched(ALIEN) && !alienHid(a.x >> 4)) { if (!c || tick & 1) a.nerve++; } else if (a.nerve) a.nerve--;
  if (a.nerve > 30 && a.sp < 16) { goTo(a, nearSpot(a.x >> 4), 0, 28); a.nerve = 0; sfx(a.x >> 4, FLEE); }   // spooked: scurry to the nearest hiding place
  if (a.st == GO) { a.left = wd16(a.tx - a.x) < 0; if (step(a.x, a.tx, a.sp)) { a.st = !alienHid(a.x >> 4) && random(2) ? ACT : WAIT; a.t = alienHid(a.x >> 4) ? random(60, 130) : random(40, 90); a.sp = 0; } }   // (out in the open it may wave)
  else if ((c && a.t > 1 && alienHid(a.x >> 4) && a.t--), --a.t == 0) {
    uint8_t r = random(c ? 3 : 5);                         // (only when you hold still does it step right out; otherwise it peeks, or dashes)
    if (r < 1) goTo(a, (a.x >> 4) + random(-70, 70), 0, 9);   // step out and look around
    else if (r < 3) { int16_t d = abs(wd((a.x >> 4) - spot(0))) <= 1 ? random(26, 34) : random(12, 20); goTo(a, (a.x >> 4) + (random(2) ? d : -d), 0, 5); }   // peek out past the edge of its cover
    else goTo(a, spot(random(nspot())), 0, 22);                 // dash to another hiding place
  }
}

// the UFO: hovers, zips about the sky, hides in the clouds, and drops low over the trees to shine its beam down. Stared at,
// it shoots off at speed: into the nearest cloud, or away across the sky.
void updateUfo() {
  Cryptid& u = cr[UFO];
  static uint8_t vis; static bool beam; if ((tick & 3) == 2) vis = seen(UFO, false, 2);
  bool c = calm();
  if (watched(UFO) && vis > 30) { if (!c || tick & 1) u.nerve++; } else if (u.nerve) u.nerve--;
  if (u.nerve > 30 && u.sp < 24) {
    if (random(2)) { uint8_t k = nearestCloud(u.x >> 4); goTo(u, CLOUD_X[k], CLOUD_Y[k] - 4, 36); }
    else goTo(u, (u.x >> 4) + (random(2) ? 260 : -260), random(3, 16), 40);
    u.nerve = 0; sfx(u.x >> 4, ZING);
  }
  if (u.st == GO) {
    bool ax = step(u.x, u.tx, u.sp); int16_t dy = u.ty - u.y, v = u.sp * 5 >> 3; u.y += dy > v ? v : dy < -v ? -v : dy;
    if (ax && abs(u.ty - u.y) < 16) { u.st = beam ? ACT : WAIT; u.t = beam ? random(60, 140) : random(40, 100); u.sp = 0; beam = false; }
  } else {
    u.y += (tick >> 3 & 1) ? 1 : -1;                        // (bobbing)
    if ((c && u.t > 1 && !inCloud(u.x >> 4, (u.y >> 4) + 5) && u.t--), --u.t == 0) {   // (held still, it lingers in the open)
      uint8_t r = random(c ? 1 : 0, 8);
      int16_t near = camX + random(-60, 190);                 // (it keeps coming back past wherever you're looking)
      if (r == 0) { uint8_t k = nearestCloud(near); goTo(u, CLOUD_X[k], CLOUD_Y[k] - 4, 14); }   // into a cloud
      else if (r < 3) { goTo(u, nearestTree(near, -1), 6, 16); beam = true; }                // over a treetop, to shine its beam down
      else if (r < 6) goTo(u, random(2) ? near : (u.x >> 4) + random(-200, 200), random(3, 18), 30);   // zip across the sky
      else goTo(u, (u.x >> 4) + random(-60, 60), random(4, 18), 10);                          // drift
    }
  }
}

// Agent Sculder, hiding in a hole in each case: every 8 seconds or so he pops up like a groundhog (quickly till his
// sunglasses show, then slowly), has a look round and ducks back down. How far up he is depends only on the time, so a
// photo redraws him from its time alone. Get over half of him in a photo and he gives you a spare photo (then stays down).
uint8_t agRise, found, gotSc;                             // (how far up he is, 0 to 12; how much longer "SCULDER! +1 PHOTO" stays up; how many cases he's been caught in)
#ifdef AGTEST
uint8_t riseAt(uint16_t t) { return 12; }                 // (for testing: always up)
#else
uint8_t riseAt(uint16_t t) { uint16_t u = (t + lv * 170) & 511; return u < 6 ? u : u < 24 ? 6 + (u - 6) / 3 : u < 120 ? 12 : u < 132 ? 131 - u : 0; }
#endif

// bonus sights: a bird that flaps across the sky now and then, and once in a while a shooting star
void updateExtras() {
  if (bird.dir && !(bird.t & 127)) sfx(bird.x >> 4, CHIRP);
  if (bird.dir) { bird.x += bird.dir * 14; bird.y += (tick / 20 & 1) ? 1 : -1; if (--bird.t == 0) { bird.dir = 0; bird.t = random(300, 700); } }
  else if (--bird.t == 0) { bird.dir = random(2) ? 1 : -1; bird.x = (camX + (bird.dir > 0 ? -12 : 140)) << 4; bird.y = (int16_t)random(12, 30) << 4; bird.t = 360; }
  if (star.dir) { star.x += star.dir * 48; star.y += 16; if (--star.t == 0) { star.dir = 0; star.t = random(500, 1200); } }
  else if (--star.t == 0) { star.dir = random(2) ? 1 : -1; star.x = (camX + (int16_t)random(30, 98)) << 4; star.y = (int16_t)random(1, 8) << 4; star.t = 14; sfx(star.x >> 4, ZING); }
}
void updateWorld() {
  if (splash) splash--;

  agRise = extra ? 0 : riseAt(tick); if (has(BIGFOOT)) updateBigfoot(); if (has(MOTHMAN)) updateMothman(); if (has(NESSIE)) updateNessie(); if (has(ALIEN)) updateAlien(); if (has(UFO)) updateUfo();
  updateExtras();
}

// ---------------------------------------------------------------------------------------------------- drawing
int16_t sx(int16_t wx) { return wd(wx - camX); }          // where a world x is on screen (may be off it)

// Greys, made of dots: 0 is black, 1 a quarter lit, 2 half, 3 three quarters, 4 white. Far things are dim and dotty, near
// things solid and bright, and everything solid gets a black edge so it stands clear of what's behind it. (The scenery is
// drawn straight into the screen's memory a column of 8 pixels at a time, which is fast.)
uint8_t dots(uint8_t g, uint8_t x) {                      // the dots of a grey down column x (bit 0 = an even row): 1 a quarter, 2 half
  if (g == 2) return x & 1 ? 0xAA : 0x55;
  return x & 1 ? 0 : x & 2 ? 0xAA : 0x55;
}
uint8_t FROM[9] = { 0xFF, 0xFE, 0xFC, 0xF8, 0xF0, 0xE0, 0xC0, 0x80, 0 };   // the rows of a byte from row n down
void drawSprite(int16_t x, int16_t y, uint24_t a, uint8_t fr = 0) {   // a picture from the FX chip (x, y in the world), with its black edge
  FX::drawBitmap(sx(x) - 1, y - 1, a, fr, dbmMasked);
}
__attribute__((noinline)) void orSpan(uint8_t* col, int8_t y0, int8_t y1, uint8_t d) {   // set rows y0 to y1-1 of a column to dots d
  if (y0 >= y1) return;
  uint8_t p0 = y0 >> 3, p1 = (y1 - 1) >> 3, a = FROM[y0 & 7], z = ~FROM[((y1 - 1) & 7) + 1];
  for (uint8_t p = p0; p <= p1; p++) { uint8_t m = (p == p0 ? a : 0xFF) & (p == p1 ? z : 0xFF), *q = col + p * 128; *q = (*q & ~m) | (d & m); }
}
void drawCryptid(uint8_t i) { int16_t x, y; uint8_t w, h; const uint8_t *m; box(i, x, y, w, h, m); drawSprite(x + 1, y + 1, boxA, boxF); }
void drawFar(bool moon = true) {                        // (no moon behind the title's letters)
  // Far away, moving at half speed as you look round: the stars, the moon and a mountain range in dim dots with snow on the
  // peaks (this layer is half as wide, so it wraps round just as the world does). Nearer: hills on the horizon with little
  // pines, in half dots, then the bright ground in front. It's added to the empty screen a column at a time, top to bottom,
  // with no dividing, as it's done 128 times a frame.
  int16_t bx0 = camX >> 1, b = bx0 - 1;                  // (the far layer is half the world's width, so it wraps round with it)
  for (uint8_t x = 0; x < 128; x++) {
    if (++b == W / 2) b = 0;
    uint8_t hb = hash(b + 1000), seg = b >> 4, f = b & 15, s1 = seg + 1 == W / 32 ? 0 : seg + 1;   // (peaks and valleys take turns, every 16 pixels)
    uint8_t y0 = seg & 1 ? 26 + (hash(seg * 7 + 3) & 3) : 13 + (hash(seg * 7 + 3) & 7), y1 = s1 & 1 ? 26 + (hash(s1 * 7 + 3) & 3) : 13 + (hash(s1 * 7 + 3) & 7);
    int8_t ry = y0 + (((int8_t)(y1 - y0) * f) >> 4); if (lv == 2 && ry < 21) ry = 21 + ((b >> 5) & 1) * 2;   // (at the crash site: flat-topped desert mesas)
    int16_t wx = wrap(camX + x);
    int16_t k = wx >> 3, k1 = k + 1 == W / 8 ? 0 : k + 1;   // (rolling hills, joined up where the world wraps)
    int8_t hy = 34 + (((hash(k) & 3) * (8 - (wx & 7)) + (hash(k1) & 3) * (wx & 7)) >> 3), top = hy;
    if (hash((wx >> 3) + 77) & 3) { int8_t c = (wx & 7) - 3; top = hy - 7 + 2 * abs(c); if (top > hy) top = hy; }   // little pines
    uint8_t m1 = dots(1, b), m2 = dots(2, b), *col = ab.sBuffer + x;
    int8_t y = ry, end = top - 1;                         // the mountain, from its ridge down to just above the hills
    if (lv < 2) {
      if (y < 19) { orSpan(col, y, 19, 0xFF); y = 19; }   // snow,
      if (y == 19) { orSpan(col, 19, 20, ~m1); y = 20; }  //   thinning out
      if (y == 20) { orSpan(col, 20, 21, m2); y = 21; }
    } else if (y < ry + 2) { orSpan(col, y, ry + 1, 0xFF); y = ry + 1; }   // (a mesa's lit flat top)
    if (y1 > y0 && y < ry + 3) { orSpan(col, y, min(ry + 3, end), m2); y = ry + 3; }   // (slopes facing the moon catch a little light)
    orSpan(col, y, end, m1);
    uint8_t h = hash(wx); col[7 * 128] = 0x60 | (!inLake(wx) && (h & 7) < 2 ? (h & 1 ? 0x18 : 0x10) : 0);   // the ground, with tufts of grass
    if ((hb & 15) == 0) { int8_t sy = (hb >> 4) + 3; if (sy < ry - 2) { ab.drawPixel(x, sy, WHITE); if (hb & 64) { ab.drawPixel(x, sy - 1, WHITE); ab.drawPixel(x, sy + 1, WHITE); } } }   // stars, some brighter
  }
  int16_t mo = pl.moon - bx0; while (mo < -W / 4) mo += W / 2; while (mo >= W / 4) mo -= W / 2;
  if (moon) FX::drawBitmap(mo - 6, 2, FX_MOON, 0, dbmMasked);
}
void drawWorld() {
  drawFar();
  // Mothman and the UFO, behind the clouds (the UFO's beam shining down from under it)
  if (has(MOTHMAN)) drawCryptid(MOTHMAN);
  if (has(UFO)) {
    Cryptid& u = cr[UFO];
    if (u.st == ACT) {                                      // the beam: a widening cone of light, flickering, down to the ground
      int16_t bx = sx(u.x >> 4); int8_t y0 = (u.y >> 4) + 12;
      for (int8_t y = y0; y < 61; y++) { int8_t hw = 3 + (y - y0) / 3; for (int8_t x = -hw; x <= hw; x++) if (((x + y + (tick >> 2)) & 3) == 0 && (uint16_t)(bx + x) < 128) ab.drawPixel(bx + x, y, WHITE); }
    }
    drawCryptid(UFO);
  }
  if (star.dir) { int16_t x = sx(star.x >> 4); if (x > -12 && x < 140) for (uint8_t k = 0; k < 3; k++) ab.fillRect(x - star.dir * (k * 3 + (star.dir < 0 ? 0 : 2)), (star.y >> 4) - k, 3, 2 - (k == 2), WHITE); }   // a shooting star, its tail thinning
  if (bird.dir) drawSprite(bird.x >> 4, bird.y >> 4, FX_BIRD, tick / 8 & 1);
  for (uint8_t i = 0; i < NCLOUD; i++) drawSprite(CLOUD_X[i] - 20, CLOUD_Y[i] - 11, FX_CLOUD);   // clouds: lit on top, dots underneath
  if (has(MOTHMAN) && (tick & 255) < 170 && (tick & 63) > 4) {   // Mothman's glowing eyes, peeking out of the cloud he's hiding in (blinking now and then, and gone a while)
    int16_t x, y; uint8_t w, h; const uint8_t *m; box(MOTHMAN, x, y, w, h, m); int8_t ey = y + (boxF ? 3 : 5);
    if (inCloud(x + 12, ey) && inCloud(x + 14, ey)) { int16_t ex = sx(x) + 12; ab.fillRect(ex - 2, ey - 1, 7, 3, BLACK); ab.drawPixel(ex, ey, WHITE); ab.drawPixel(ex + 2, ey, WHITE); }
  }
  // Bigfoot, behind the trees
  if (has(BIGFOOT)) drawCryptid(BIGFOOT);
  if (has(ALIEN)) drawCryptid(ALIEN);
  // Nessie and her humps, then the water over everything under the surface
  if (nesRise && has(NESSIE)) {
    Cryptid& n = cr[NESSIE];
    if (nesRise > 8) for (uint8_t k = 1; k <= 2; k++) drawSprite((n.x >> 4) + (n.left ? 4 + 13 * k : -14 - 13 * k), SURF - 3, FX_HUMP);
    drawCryptid(NESSIE);
  }
  for (uint8_t x = 0; x < 128; x++) {
    int16_t wx = wrap(camX + x); if (!inLake(wx)) continue;
    // a pond lying in the ground: its far shore on top, curving down at each end to meet the ground in front
    int16_t e = min(wx - LAKE0, LAKE1 - 1 - wx); uint8_t hh = e < 20 ? pgm_read_byte(POND + e) : 6, top = 60 - hh * 3 / 2, bot = 60;
    uint8_t s = top + (hh == 6 && ((wx + (tick >> 3)) & 15) >= 8);   // (the far shore, the water gently lapping at it)
    uint8_t* col = ab.sBuffer + x; orSpan(col, SURF, 64, 0); orSpan(col, s, s + 2, 0xFF); orSpan(col, bot + 1, 63, 0xFF);   // (water, and the bank in front, over anything sunk in it)
    for (uint8_t r = 0; r < 2; r++) {                     // a few ripples, drifting
      uint8_t y = SURF + 3 + r * 3; if (y > s + 2 && y + 2 < bot && ((wx + (tick >> 5) + r * 9 + hash(r + (wx >> 4))) & 31) < 5 + r * 3) ab.drawFastVLine(x, y, 2, WHITE);
    }
  }
  for (uint8_t i = 0; i < NTREE; i++) if (lv == 2) drawSprite(TREE_X[i] - 12, 21, FX_CACTUS); else drawSprite(TREE_X[i] - 15, TREE_TOP, FX_TREE);   // pine trees, in front of the water's edge (the shape inPine() hides with)
  for (uint8_t i = 0; i < pl.nrock; i++) drawSprite(pl.rock[i] - 16, FLOOR - 16, FX_ROCK);
  if (SHIP_X >= 0) {
  // the crashed saucer, its nose buried in the ground, with dirt heaped up round it, then the smoke
  drawSprite(SHIP_X - 28, SHIP_Y, FX_SHIP);
  if (abs(wd((cr[ALIEN].x >> 4) - spot(0))) <= 1 && cr[ALIEN].st != GO && (tick & 4)) {   // the alien's behind it, fixing it: sparks
    uint8_t h = hash(tick >> 2); ab.fillRect(sx(SHIP_X - 6 + (h & 7)), SHIP_Y + 2 + (h >> 5), 2, 2, WHITE); }
  drawSprite(SHIP_X + 24, FLOOR - 2, FX_PUFF4);   // (dirt thrown up)
  static const uint32_t PF[] PROGMEM = { FX_PUFF1, FX_PUFF2, FX_PUFF3, FX_PUFF4, FX_PUFF5 };
  uint8_t a0 = 0, i0 = 0; for (uint8_t i = 0; i < 8; i++) { uint8_t a = (tick + i * 28) % 224; if (a >= a0) { a0 = a; i0 = i; } }
  for (uint8_t n = 0; n < 8; n++) {                         // the smoke (oldest first, so newer puffs sit in front)
    int16_t x; int8_t y; uint8_t r = puff((i0 - n) & 7, x, y);
    drawSprite(x - r + 1, y - r + 1, pgm_read_dword(PF + r));
  }
  }

  if (agRise) drawSprite(pl.hole - 5, 61 - agRise, FX_SCULDER);   // Sculder, and his hole: dark, a little dirt heaped either side
  ab.fillRect(sx(pl.hole) - 5, 61, 11, 3, BLACK); drawSprite(pl.hole - 10, 59, FX_DIRT);

  for (uint8_t k = 0; k < 4 && splash; k++) {            // the splash: drops thrown up and falling back
    uint8_t a = 24 - splash; int16_t dx = (k * 2 - 3) * a / 4; int8_t dy = a * (24 - a) / (k & 1 ? 14 : 9);
    ab.fillRect(sx(splX + dx), SURF - dy, 2, 2, WHITE);
  }
  if (cr[NESSIE].st == WAIT && cr[NESSIE].t < 60 && (tick & 8)) {   // bubbles where she's about to come up
    int16_t b = sx(cr[NESSIE].x >> 4); uint8_t k = tick >> 3 & 1; ab.fillRect(b - 2 + k * 3, SURF - 1 - k, 2, 2, WHITE); ab.fillRect(b + 2 - k * 4, SURF - 2 * k, 2, 2, WHITE);
  }
}

// ---------------------------------------------------------------------------------------------------- photos
// A photo keeps where everything was when you took it (not its pixels, which would fill the memory), and is drawn again for
// the reveal at the end: the same world, the same moment.
uint8_t best[NCRYPT];                                       // (each cryptid's best photo this case, in %)
struct Photo { Cryptid c[NCRYPT]; uint8_t ag; Extra bird, star; int16_t cam; uint16_t t; uint8_t rise; int8_t fx, fy; uint8_t who, pct, got; bool dbl, gotBird, gotStar, gotAgent; uint16_t pts; };   // (the whole world as it was, and how it scored)
Photo ph[FILM + 1];                                         // (+1: the spare photo Sculder gives you)
uint8_t shots;
const char N0[] PROGMEM = "BIGFOOT"; const char N1[] PROGMEM = "NESSIE"; const char N2[] PROGMEM = "MOTHMAN"; const char N3[] PROGMEM = "ALIEN"; const char N4[] PROGMEM = "UFO";
const char* const NAMES[] PROGMEM = { N0, N1, N2, N3, N4 };
const char PLUS1[] PROGMEM = "+1 PHOTO";
const char C0[] PROGMEM = "PINE WOODS"; const char C1[] PROGMEM = "MISTY LAKE"; const char C2[] PROGMEM = "CRASH SITE";
const char* const CASES[] PROGMEM = { C0, C1, C2 };

bool inFrame(int16_t wx, int16_t wy) { int16_t dx = wd(wx - (camX + fx)); return dx >= 0 && dx < FW && wy >= fy && wy < fy + FH; }
void takePhoto() {                                         // (called after the world is drawn, before the viewfinder)
  Photo& p = ph[shots];
  memcpy(p.c, cr, sizeof cr); p.bird = bird; p.star = star; p.cam = camX; p.t = tick; p.rise = nesRise; p.fx = fx; p.fy = fy;
  p.who = 255; p.pct = 0; p.pts = 0; p.got = 0; uint8_t good = 0;
  for (uint8_t i = 0; i < NCRYPT; i++) {
    if (!has(i)) continue;
    uint8_t s = seen(i, true); if (s == 0) continue;
    if (s > best[i]) best[i] = s;
    if (s >= 50) good++;
    if (s >= 30) p.got |= 1 << i;                         // (which cryptids it's a photo of)
    if (p.who == 255 || s > p.pct) { p.who = i; p.pct = s; }
  }
#ifdef AUTOPASS
  for (uint8_t i = 0; i < NCRYPT; i++) if (has(i)) best[i] = 80;
#endif
  p.pts = p.pct * 10;                                       // (simple: 10 points for every 1% of the cryptid you caught, so 82% is 820)
  p.dbl = good >= 2; if (p.dbl) p.pts *= 2;
  { int16_t bx = bird.x >> 4, by = (bird.y >> 4) + 2; p.gotBird = !(p.got >> MOTHMAN & 1) && bird.dir && inFrame(bx + 1, by) && inFrame(bx + 5, by) && !inCloud(bx + 3, by); } if (p.gotBird) p.pts += 300;   // bonus sights
  p.gotStar = star.dir && inFrame(star.x >> 4, star.y >> 4); if (p.gotStar) p.pts += 500;

  p.ag = agRise; p.gotAgent = agRise > 6 && inFrame(pl.hole - 5, 61 - agRise) && inFrame(pl.hole + 5, 60); if (p.gotAgent) { extra = 1; found = 120; }   // (Sculder, over half way up and all in the shot: a spare photo, once a case)

  shots++;
  snd.tones(SHUTTER);
}

// ---------------------------------------------------------------------------------------------------- screens
enum { TITLE, INTRO, PLAY, SHOW, CASE, TOTAL };
uint8_t scr = TITLE, showN, flash, doneT;
uint16_t total, psum, secs, speed, caseP[3], hiScore; uint8_t page, shown, cracked; bool newBest;   // (secs: how long a case took; shown: how
                                                          //  much of Sculder's page is out, or which photo's been drawn)
uint32_t startMs;
bool passed() { for (uint8_t i = 0; i < NCRYPT; i++) if (has(i) && best[i] < 50) return false; return true; }   // half of every cryptid in the case
void stopClock() { if (!secs) { secs = (millis() - startMs) / 1000; if (secs > 599) secs = 599; if (!secs) secs = 1; } }
const uint16_t SPEED_PTS[] PROGMEM = { 600, 300, 100 };   // a case done in under 1 minute, 2, 3
// what kind of photographer you are, by your total
const char R0[] PROGMEM = "LENS CAP ON"; const char R1[] PROGMEM = "THUMB IN THE SHOT"; const char R2[] PROGMEM = "BLURRY BLOB GUY";
const char R3[] PROGMEM = "WEEKEND TOURIST"; const char R4[] PROGMEM = "TABLOID SNAPPER"; const char R5[] PROGMEM = "CRYPTID HUNTER";
const char R6[] PROGMEM = "NAT GEO MATERIAL"; const char R7[] PROGMEM = "LEGEND OF THE WOODS";
const char* const RANKS[] PROGMEM = { R0, R1, R2, R3, R4, R5, R6, R7 }; const uint16_t RANK_AT[] PROGMEM = { 500, 1500, 3000, 5000, 7000, 9000, 11000 };

// Text: just the letters the game uses, from the Arduboy's own font (the whole font won't fit).
const char GLYPHS[] PROGMEM = "0123456789ABCDEFGHIKLMNOPRSTUWY+.";
const uint8_t FONT[] PROGMEM = { 0x3e, 0x51, 0x49, 0x45, 0x3e, 0x00, 0x42, 0x7f, 0x40, 0x00, 0x72, 0x49, 0x49, 0x49, 0x46, 0x21, 0x41, 0x49, 0x4d, 0x33, 0x18, 0x14, 0x12, 0x7f, 0x10, 0x27, 0x45, 0x45, 0x45, 0x39, 0x3c, 0x4a, 0x49, 0x49, 0x31, 0x41, 0x21, 0x11, 0x09, 0x07, 0x36, 0x49, 0x49, 0x49, 0x36, 0x46, 0x49, 0x49, 0x29, 0x1e, 0x7c, 0x12, 0x11, 0x12, 0x7c, 0x7f, 0x49, 0x49, 0x49, 0x36, 0x3e, 0x41, 0x41, 0x41, 0x22, 0x7f, 0x41, 0x41, 0x41, 0x3e, 0x7f, 0x49, 0x49, 0x49, 0x41, 0x7f, 0x09, 0x09, 0x09, 0x01, 0x3e, 0x41, 0x41, 0x51, 0x73, 0x7f, 0x08, 0x08, 0x08, 0x7f, 0x00, 0x41, 0x7f, 0x41, 0x00, 0x7f, 0x08, 0x14, 0x22, 0x41, 0x7f, 0x40, 0x40, 0x40, 0x40, 0x7f, 0x02, 0x1c, 0x02, 0x7f, 0x7f, 0x04, 0x08, 0x10, 0x7f, 0x3e, 0x41, 0x41, 0x41, 0x3e, 0x7f, 0x09, 0x09, 0x09, 0x06, 0x7f, 0x09, 0x19, 0x29, 0x46, 0x26, 0x49, 0x49, 0x49, 0x32, 0x03, 0x01, 0x7f, 0x01, 0x03, 0x3f, 0x40, 0x40, 0x40, 0x3f, 0x3f, 0x40, 0x38, 0x40, 0x3f, 0x03, 0x04, 0x78, 0x04, 0x03, 0x08, 0x08, 0x3e, 0x08, 0x08, 0x00, 0x00, 0x60, 0x60, 0x00 };
uint8_t ink = WHITE; bool inRam;                          // (inRam: tiny()'s words are in memory, read from the FX chip)
void letter(int16_t& x, int8_t y, char c, uint8_t sz) {
  for (uint8_t g = 0; g < sizeof(GLYPHS) - 1; g++) if (pgm_read_byte(GLYPHS + g) == c)
    for (uint8_t col = 0; col < 5; col++) { uint8_t b = pgm_read_byte(FONT + g * 5 + col); for (uint8_t r = 0; r < 7; r++) if (b >> r & 1) ab.fillRect(x + col * sz, y + r * sz, sz, sz, ink); }
  x += 6 * sz;
}
void txt(int16_t x, int8_t y, const char* s, uint8_t sz = 1) { char c; while ((c = pgm_read_byte(s++))) letter(x, y, c, sz); }   // (s in PROGMEM)
int16_t num(int16_t x, int8_t y, uint16_t n, uint8_t sz = 1) { char b[6]; uint8_t i = 0; do b[i++] = '0' + n % 10; while (n /= 10); while (i) letter(x, y, b[--i], sz); return x; }
void centred(int8_t y, const char* s) { txt(64 - strlen_P(s) * 3, y, s); }
const uint8_t VF[] PROGMEM = { 0, 0, 7, 2, 0, 0, 2, 6, 33, 0, 7, 2, 38, 0, 2, 6, 0, 26, 7, 2, 0, 22, 2, 6, 33, 26, 7, 2, 38, 22, 2, 6, 17, 14, 7, 1, 20, 11, 1, 7 };
void drawFrame() {                                        // the viewfinder: four thick corners and a little cross in the middle
  for (uint8_t c = 0; c < 2; c++) for (uint8_t i = 0; i < sizeof VF; i += 4) {   // (black edges first, then the white over them)
    int16_t x = fx + pgm_read_byte(VF + i), y = fy + pgm_read_byte(VF + i + 1); uint8_t w = pgm_read_byte(VF + i + 2), h = pgm_read_byte(VF + i + 3);
    if (c) ab.fillRect(x, y, w, h, WHITE); else ab.fillRect(x - 1, y - 1, w + 2, h + 2, BLACK);
  }
}
void drawFilm() {                                         // photos left, top right
  ab.fillRect(106, 0, 22, 9, BLACK); FX::drawBitmap(107, 0, FX_ICON, 0, dbmMasked);
  num(120, 1, film() - shots);
}

void tiny(uint8_t x, uint8_t y, const char* s, uint8_t n, uint8_t colour = WHITE);
void play() {
  // the viewfinder: arrows move it; pushed against the left or right edge, you look round instead
  if (shots < film()) {
    static uint16_t acc; static uint8_t spd;               // (from 2.14 pixels a frame, speeding up to 3.4 while you hold it)
    if (ab.buttonsState() & (LEFT_BUTTON | RIGHT_BUTTON | UP_BUTTON | DOWN_BUTTON)) { if (spd < 15) spd++; still = 0; } else { spd = 0; if (still < 999) still++; }
    acc += 214 + spd * 17 / 2; uint8_t v = acc / 100; acc %= 100;
    for (uint8_t k = 0; k < v; k++) {
      if (ab.pressed(LEFT_BUTTON)) { if (fx > 0) fx--; else camX = wrap(camX - 1); }
      if (ab.pressed(RIGHT_BUTTON)) { if (fx < 128 - FW) fx++; else camX = wrap(camX + 1); }
      if (ab.pressed(UP_BUTTON) && fy > 0) fy--;
      if (ab.pressed(DOWN_BUTTON) && fy < 64 - FH) fy++;
    }
  }
  updateWorld();
  drawWorld();
  if (ab.justPressed(B_BUTTON) && shots < film() && !flash) { takePhoto(); flash = 14; if (shots == film() || passed()) stopClock(); }   // (the clock stops once you've got them all, or run out of film)
  if (shots < film() || flash) drawFrame();
  if (flash) {                                            // snap: a white flash, then the shutter shuts and opens again
    flash--;
    if (flash >= 11) ab.fillScreen(WHITE);
    else { uint8_t c = flash > 5 ? 11 - flash : flash, hh = c * (FH / 2) / 5; ab.fillRect(fx, fy, FW, hh, BLACK); ab.fillRect(fx, fy + FH - hh, FW, hh, BLACK); }
  }
  drawFilm();
  if (found && !flash) { found--; ab.fillRect(28, 0, 72, 9, BLACK); tiny(31, 2, PSTR("SCULDER! +1 PHOTO"), 17, WHITE); }   // (you caught him)
#ifdef SHOWSEEN
  { ab.fillRect(0, 0, 100, 8, BLACK); uint8_t t = 0; for (uint8_t i = NCRYPT; i--; ) if (has(i) && best[i] < 50) t = i;   // (for the test bot: the cryptid still needed,
    int16_t x, y; uint8_t w, h; const uint8_t *m; box(t, x, y, w, h, m);                                         //  how much of it's in the frame, and where it is)
    num(0, 0, seen(t, true)); num(24, 0, constrain(wd(x + w / 2 - (camX + fx + FW / 2)) + 500, 0, 999)); num(54, 0, y + h / 2 - (fy + FH / 2) + 100); num(78, 0, seen(t, false)); }
#endif
  if (shots >= film() && !flash && ++doneT > 50) { scr = SHOW; showN = 0; shown = 255; psum = 0; snd.tone(700, 60, 1000, 90); }
}

const char TINY[] PROGMEM = "ABCDEFGHIKLOPRSTUVY,.\'0123456789+-:%!J";   // a tiny 3x5 font
const uint8_t TINYF[] PROGMEM = { 0x1e, 0x05, 0x1e, 0x1f, 0x15, 0x0a, 0x0e, 0x11, 0x11, 0x1f, 0x11, 0x0e, 0x1f, 0x15, 0x11, 0x1f, 0x05, 0x01, 0x0e, 0x11, 0x1d, 0x1f, 0x04, 0x1f, 0x11, 0x1f, 0x11, 0x1f, 0x04, 0x1b, 0x1f, 0x10, 0x10, 0x0e, 0x11, 0x0e, 0x1f, 0x05, 0x02, 0x1f, 0x05, 0x1a, 0x12, 0x15, 0x09, 0x01, 0x1f, 0x01, 0x1f, 0x10, 0x1f, 0x0f, 0x10, 0x0f, 0x03, 0x1c, 0x03, 0x10, 0x08, 0x00, 0x00, 0x10, 0x00, 0x00, 0x03, 0x00, 0x1f, 0x11, 0x1f, 0x12, 0x1f, 0x10, 0x1d, 0x15, 0x17, 0x11, 0x15, 0x1f, 0x07, 0x04, 0x1f, 0x17, 0x15, 0x09, 0x1f, 0x15, 0x1d, 0x01, 0x19, 0x07, 0x1f, 0x15, 0x1f, 0x17, 0x15, 0x1f, 0x04, 0x0e, 0x04, 0x04, 0x04, 0x04, 0x00, 0x0a, 0x00, 0x19, 0x04, 0x13, 0x00, 0x17, 0x00, 0x08, 0x10, 0x0f };
const uint8_t WIDE[] PROGMEM = { 0x1f, 0x02, 0x04, 0x02, 0x1f, 0x1f, 0x02, 0x04, 0x1f, 0x00, 0x1f, 0x08, 0x04, 0x08, 0x1f };   // (M, N and W, wider, so they read clearly)
uint8_t tinyW(char c) { return c == 'M' || c == 'W' ? 5 : c == 'N' ? 4 : 3; }
void tinyChar(uint8_t x, uint8_t y, char c, uint8_t colour) {
  const uint8_t* g = c == 'M' ? WIDE : c == 'N' ? WIDE + 5 : c == 'W' ? WIDE + 10 : 0;
  if (!g) for (uint8_t k = 0; k < sizeof(TINY) - 1; k++) if (pgm_read_byte(TINY + k) == c) g = TINYF + k * 3;
  if (g) for (uint8_t col = 0; col < tinyW(c); col++) { uint8_t b = pgm_read_byte(g + col); for (uint8_t r = 0; r < 5; r++) if (b >> r & 1) ab.drawPixel(x + col, y + r, colour); }
}
void tiny(uint8_t x, uint8_t y, const char* s, uint8_t n, uint8_t colour) {   // the first n letters of s (^ switches to bold, bigger letters)
  uint8_t tx = x; bool big = false;
  for (uint8_t i = 0; i < n; i++) {
    char c = inRam ? s[i] : pgm_read_byte(s + i); if (!c) return;
    if (c == '^') { big = !big; continue; }
    if (c == '\n') { tx = x; y += big ? 10 : 7; continue; }
    if (big) { for (uint8_t k = 0; k < 2; k++) { int16_t t = tx; letter(t, y + k, c, 1); } tx += 6; continue; }   // (bold: drawn twice, a pixel apart)
    tinyChar(tx, y, c, colour); tx += tinyW(c) + 1;
  }
}
uint8_t digits(uint16_t n) { uint8_t d = 1; while (n >= 10) { n /= 10; d++; } return d; }
void tinyNum(uint8_t x, uint8_t y, uint16_t n) { for (uint8_t d = digits(n); d--; ) { tinyChar(x + d * 4, y, '0' + n % 10, WHITE); n /= 10; } }
void tinyPts(uint8_t y, uint16_t pts) {                    // points at the right edge: +1500, or 0 for none
  if (!pts) { tinyChar(124, y, '0', WHITE); return; }   // (nothing scores 0)
  uint8_t x = 127 - (digits(pts) + 1) * 4; tinyChar(x, y, '+', WHITE); tinyNum(x + 4, y, pts);
}
uint8_t tinyLen(const char* s) { uint8_t n = 0; char c; while ((c = pgm_read_byte(s++))) n += tinyW(c) + 1; return n - 1; }
const char I0[] PROGMEM = "FILM"; const char I1[] PROGMEM = "WASTED"; const char I2[] PROGMEM = "YOU"; const char I3[] PROGMEM = "BLINKED";
const char I4[] PROGMEM = "PURE"; const char I5[] PROGMEM = "NOTHING"; const char I6[] PROGMEM = "TRY"; const char I7[] PROGMEM = "AIMING";
const char I8[] PROGMEM = "NICE"; const char I9[] PROGMEM = "DIRT.";
const char* const INSULTS[] PROGMEM = { I0, I1, I2, I3, I4, I5, I6, I7, I8, I9 };   // (for a photo of nothing alive at all)
void showPhoto() {                                        // one photo, twice the size, with how it scored
  Photo& p = ph[showN];
  // put the world back as it was, draw it, keep just the photo's part of the screen, and draw that twice the size
  static uint8_t bits[FW * FH / 8];                        // (done once for each photo, as it comes up: it's slow)
  if (showN != shown) {
    shown = showN;
    uint16_t now = tick; tick = p.t; camX = p.cam;          // (the next case starts everything afresh, so no need to keep the live world)
    memcpy(cr, p.c, sizeof cr); bird = p.bird; star = p.star; nesRise = p.rise; agRise = p.ag;
    drawWorld(); tick = now;
    memset(bits, 0, sizeof bits);
    for (uint8_t x = 0; x < FW; x++) for (uint8_t y = 0; y < FH; y++) if (ab.getPixel(p.fx + x, p.fy + y)) { uint16_t k = y * FW + x; bits[k >> 3] |= 1 << (k & 7); }
  }
  ab.clear();
  ab.drawRect(0, 2, FW * 2 + 4, FH * 2 + 4, WHITE);
  for (uint8_t x = 0; x < FW; x++) for (uint8_t y = 0; y < FH; y++) { uint16_t k = y * FW + x; if (bits[k >> 3] >> (k & 7) & 1) ab.fillRect(2 + x * 2, 4 + y * 2, 2, 2, WHITE); }
  // the card beside it, everything centred on x 106: which photo, who's in it, how much of them (big), how good that is,
  // any bonus, and the points
  tiny(92, 3, PSTR("PHOTO"), 5); tinyNum(116, 3, showN + 1);
  const char* ex[4]; uint8_t ne = 0;                        // (bonuses take turns on one line)
  if (p.dbl) ex[ne++] = PSTR("DOUBLE!");
  if (p.gotBird) ex[ne++] = PSTR("BIRD!");
  if (p.gotStar) ex[ne++] = PSTR("STAR!");
  if (p.gotAgent) ex[ne++] = PLUS1;
  if (ne) { const char* b = ex[tick / 40 % ne]; tiny(106 - tinyLen(b) / 2, 46, b, 9); }
  if (p.who == 255) {                                       // no cryptid in it: Sculder, or else a word from him
    const char *a = PSTR("FOUND"), *b = PSTR("SCULDER");
    if (p.gotAgent) {}                                      // ("FOUND SCULDER")
    else if (p.gotBird) { a = PSTR("NICE"); b = PSTR("BIRD"); }
    else if (p.gotStar) { a = PSTR("LUCKY"); b = PSTR("STAR"); }
    else { uint8_t k = hash(p.t) % 5 * 2; a = (const char*)pgm_read_ptr(INSULTS + k); b = (const char*)pgm_read_ptr(INSULTS + k + 1); }
    txt(107 - strlen_P(a) * 3, 13, a); txt(107 - strlen_P(b) * 3, 25, b);
  }
  else {
    const char* n = (const char*)pgm_read_ptr(NAMES + p.who); txt(107 - strlen_P(n) * 3, 12, n);
    uint8_t w = digits(p.pct) * 12 + 4, x = 106 - w / 2; num(x, 22, p.pct, 2); tinyChar(x + w - 4, 31, '%', WHITE);
    const char* g = p.pct >= 97 ? PSTR("PERFECT!") : p.pct >= 80 ? PSTR("GREAT") : p.pct >= 50 ? PSTR("GOOD") : PSTR("PEEKING"); tiny(106 - tinyLen(g) / 2, 39, g, 9);
  }
  int16_t e = 106 - (digits(p.pts) + (p.pts ? 1 : 0)) * 3; if (p.pts) letter(e, 55, '+', 1); num(e, 55, p.pts);
  if (ab.justPressed(B_BUTTON)) {
    psum += p.pts;
    if (++showN >= film()) {                                // the case's result: did you get half of every cryptid in it
      speed = 0;
      if (passed()) for (uint8_t k = 0; k < 3; k++) if (secs < (k + 1) * 60) { speed = pgm_read_word(SPEED_PTS + k); break; }
      gotSc += extra;                                     // (how many cases you've found Sculder in: all 3 is a bonus)
      caseP[lv] = psum + (passed() ? 1000 + speed : 0); if (gotSc == 3) caseP[lv] += 1500;
      scr = CASE; if (passed()) snd.tone(523, 80, 659, 80, 784, 160); else snd.tone(300, 150, 200, 300);
    }
    else snd.tone(p.pct >= 97 ? 1300 : 900, 40, 1500, 60);
  }
}

void pressB(uint8_t x, uint8_t y) { ab.fillRect(x, y, 33, 9, BLACK); ab.drawRect(x, y, 33, 9, WHITE); tiny(x + 3, y + 2, PSTR("PRESS B"), 7, WHITE); }
void talk(uint8_t first, uint8_t n, uint8_t then);
void title() {
  lv = 0;
  camX = wrap(camX + (tick & 1)); drawFar(false);         // (just the far-off hills and mountains behind the name)
  FX::drawBitmap(0, 0, FX_TITLE, 0, dbmMasked);            // the name in big 3D letters, and a film camera
  if (!snd.playing()) snd.tones(TUNE);                     // (the tune, over and over while the title's up)
  if (ab.justPressed(A_BUTTON)) { ab.audio.toggle(); ab.audio.saveOnOff(); snd.tone(1000, 50, 1500, 80); }   // A: sound on or off (remembered; a beep says it's on)
  bool on = ab.audio.enabled(); ab.fillRect(60, 46, 60, 13, BLACK); FX::drawBitmap(61, 50, FX_SPEAKER, !on, dbmWhite); const char* w = on ? PSTR("SOUND ON") : PSTR("SOUND OFF"); tiny(72, 51, w, 9, WHITE); FX::drawBitmap(on ? 108 : 111, 49, FX_ABUTTON, 0, dbmWhite);   // (3 past the words)
  if (tick & 32) pressB(22, 50);                          // (under the camera)
  if (ab.justPressed(B_BUTTON)) { randomSeed(micros() ^ tick); lv = 0; total = 0; cracked = 0; memset(caseP, 0, sizeof caseP); gotSc = 0; 
#ifdef START_LV
    lv = START_LV;
#endif
    talk(lv * 3, 3, PLAY); snd.tone(900, 40); }
}

// Agent Sculder of the FBI talks to you, a page at a time, in a speech bubble, talking as the words come out: he briefs
// you before each case (and owns up to why there are only 3 photos), and tells you how it went at the end.
// B: on (or all of a page at once). (^ switches to the bigger letters and back.)
uint8_t talkEnd, talkThen;                         // (which pages he says, and where to go after)
void talk(uint8_t first, uint8_t n, uint8_t then) { scr = INTRO; page = first; talkEnd = first + n; talkThen = then; shown = 0; }
void startCase() { scr = PLAY; shots = 0; extra = 0; found = 0; doneT = 0; flash = 0; fx = 44; fy = 18; camX = lv * 160; resetCryptids(); startMs = millis(); secs = 0; memset(best, 0, sizeof best);
#ifdef AGTEST
  camX = pl.hole - 64; fy = 36;
#endif
}   // (each case opens on its own sight: the woods, the lake, the wreck)
void intro() {
  static char s[96]; FX::readDataBytes(FX_TEXT + page * 96, (uint8_t*)s, 96); uint8_t len = strlen(s);   // (what he's saying: art/speech.py)
  FX::drawBitmap(0, 0, FX_AGENT, 0, dbmOverwrite);         // him
  bool talking = shown < len;
  ab.fillRect(52, 2, 75, 61, WHITE); ab.drawPixel(52, 2, BLACK); ab.drawPixel(126, 2, BLACK); ab.drawPixel(52, 62, BLACK); ab.drawPixel(126, 62, BLACK);
  for (uint8_t k = 0; k < 6; k++) ab.drawFastHLine(46 + k, 33 - k, 7 - k, WHITE);   // the speech bubble, its tail pointing at him
  ink = BLACK; inRam = true; tiny(55, 5, s, shown, BLACK); inRam = false; ink = WHITE;
  static uint8_t acc, hold, mouth;                          // (a letter every 2.7 frames, a short pause at a blank line, and how long his mouth stays open)
  if (!shown) hold = mouth = 0;
  if (hold && talking) hold--;
  else if (talking && (acc += 10) >= 27) { acc -= 27; char c = s[shown++]; if (((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) && (shown & 1)) { snd.tone(140 + (c & 15) * 12, 50); mouth = 3; } if (c == '\n' && s[shown] == '\n') hold = 20; }   // (a mumble for each word)
  else if (!talking && (tick & 32)) FX::drawBitmap(115, 51, FX_BBUTTON, 0, dbmBlack);   // (B, in a circle: on you go)
  if (mouth) { mouth--; ab.fillRect(21, 35, 7, 3, BLACK); }   // (his mouth opens only with the sound of a word, never in a pause)
  if (ab.justPressed(B_BUTTON)) {
    if (talking) { shown = len; mouth = 0; snd.noTone(); }
    else if (++page < talkEnd) shown = 0;
    else { snd.tone(900, 40); if (talkThen == PLAY) startCase(); else scr = talkThen; }
  }
}

void setup() {
  ab.boot(); ab.display(); FX::begin(FX_DATA_PAGE, FX_SAVE_PAGE); ab.flashlight(); ab.systemButtons(); ab.audio.begin(); ab.waitNoButtons();   // (begin(), without the logo: there's no room for it)
  ab.setFrameRate(60);
  resetCryptids();                                        // (the title's hills need a place: the woods)
  if (!FX::loadGameState(hiScore)) hiScore = 0;            // (the best score, saved on the FX chip)
}

void row(uint8_t y, const char* label, uint16_t pts) { tiny(1, y, label, 20); tinyPts(y, pts); }
void caseResult() {                                       // after a case's photos: did you get half of every cryptid in it
  bool ok = passed();
  tiny(1, 1, PSTR("CASE"), 4); tinyNum(21, 1, lv + 1); tiny(29, 1, (const char*)pgm_read_ptr(CASES + lv), 10); ab.drawFastHLine(0, 7, 128, WHITE);
  uint8_t y = 10;
  for (uint8_t i = 0; i < NCRYPT; i++) if (has(i)) {        // each cryptid: your best shot of it, and whether that's enough
    tiny(1, y, (const char*)pgm_read_ptr(NAMES + i), 9); tinyNum(40, y, best[i]); tinyChar(40 + digits(best[i]) * 4, y, '%', WHITE);
    const char* v = best[i] >= 50 ? PSTR("GOT IT") : PSTR("NEED 50%"); tiny(127 - tinyLen(v), y, v, 9); y += 7;
  }
  row(++y, PSTR("PHOTO POINTS"), psum); y += 7;
  if (ok) { row(y, PSTR("CASE CRACKED"), 1000); y += 7;
    tiny(1, y, PSTR("TIME"), 4); tinyNum(21, y, secs / 60); tinyChar(25, y, ':', WHITE); tinyNum(29, y, secs % 60 / 10); tinyNum(33, y, secs % 10);
    tinyPts(y, speed); y += 7; }
  else { centred(y + 1, PSTR("CASE CLOSED")); y += 10; }
  if (extra) { tiny(1, y, PSTR("FOUND SCULDER"), 13); tiny(96, y, PLUS1, 8); }   // (if you caught Sculder)
  if (gotSc == 3) row(y + 7, PSTR("SCULDER IN ALL 3"), 1500);   // (only ever on the last case, which has room for it)
  ab.drawFastHLine(0, 52, 128, WHITE); tiny(1, 57, PSTR("CASE TOTAL"), 10); num(127 - digits(caseP[lv]) * 6, 55, caseP[lv]);
  if (tick & 32) pressB(47, 55);
  if (ab.justPressed(B_BUTTON)) {
    total += caseP[lv]; snd.tone(900, 40);
    if (!ok) { bool none = true; for (uint8_t i = 0; i < film(); i++) if (ph[i].who != 255 || ph[i].gotAgent || ph[i].gotBird || ph[i].gotStar) none = false; talk(none ? 10 : 9, 1, TOTAL); }   // (photos of nothing at all get a word of their own)
    else if (++cracked, lv == 2) talk(11, 2, TOTAL);
    else { lv++; talk(lv * 3, 3, PLAY); }
    if (scr == INTRO && talkThen == TOTAL) { newBest = total > hiScore; if (newBest) { hiScore = total; FX::saveGameState(hiScore); } }
  }
}
void finalScore() {                                       // the case file: each case's points, the total and what kind of photographer you are
  tiny(1, 1, PSTR("CASE FILE"), 9); ab.drawFastHLine(0, 7, 128, WHITE);
  for (uint8_t c = 0; c < 3; c++) {
    uint8_t y = 9 + c * 7; tinyNum(1, y, c + 1); tiny(8, y, (const char*)pgm_read_ptr(CASES + c), 10);
    if (c < cracked) tinyPts(y, caseP[c]);
    else if (c == cracked) { tiny(64, y, PSTR("CLOSED"), 6); tinyPts(y, caseP[c]); }   // (the case you lost: what its photos scored)
    else tiny(124, y, PSTR("-"), 1);                       // (cases you never got to)
  }
  ab.drawFastHLine(0, 29, 128, WHITE);
  tiny(1, 36, PSTR("TOTAL"), 5); num(127 - digits(total) * 12, 31, total, 2);
  { uint8_t r = 0; while (r < 7 && total >= pgm_read_word(RANK_AT + r)) r++; centred(46, (const char*)pgm_read_ptr(RANKS + r)); }   // what kind of photographer you are
  if (newBest && (tick & 16)) tiny(1, 56, PSTR("NEW BEST!"), 9); else if (!newBest) { tiny(1, 56, PSTR("BEST"), 4); tinyNum(19, 56, hiScore); }
  if (tick & 32) pressB(94, 54);
  if (ab.justPressed(B_BUTTON)) { scr = TITLE; snd.tone(900, 40); }
}

void loop() {
  if (!ab.nextFrame()) return;
  ab.pollButtons(); ab.clear(); tick++;
  switch (scr) {
    case TITLE: title(); break;
    case INTRO: intro(); break;
    case PLAY: play(); break;
    case SHOW: showPhoto(); break;
    case CASE: caseResult(); break;
    case TOTAL: finalScore(); break;
  }
  FX::display();
}
