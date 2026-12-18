// MINECART MAYHEM, for the Arduboy FX. By jaychugstein.
// The miner pushes his cart out of the daylight and into the mine (mash A: the clock's already running), hops in at the brink
// and down it goes, through the mine and out the other side. B jumps the holes and up onto higher rail; hold A and he tucks
// down and it goes faster. Out in the daylight, mash A to hop out and dig his heels in before the buffer stop. Diamonds take
// a second off each. The same track every run: the best score and the most diamonds in a run are saved.
// (game.h makes the track and runs the ride; this file draws it and runs the screens)

#include <Arduboy2.h>
#include <ArduboyTones.h>
#include <ArduboyFX.h>
#include "fxdata.h"
#include "game.h"

Arduboy2Base ab;
ArduboyTones snd(ab.audio.enabled);

// ---------------------------------------------------------------- text (the same little fonts as the other games)
uint8_t glyph[6];   // a character of a font, fetched from the FX chip: its width, then 5 columns
uint8_t glyphW(char c, bool big) { if (c < 32 || c > 95) return 0; FX::readDataBytes(FX_FONT + (big ? 0 : 384) + (c - 32) * 6, glyph, 6); return glyph[0]; }
uint8_t textW(const char* s, bool big) { uint8_t w = 0; while (*s) { uint8_t g = glyphW(*s++, big); if (g) w += g + 1; } return w ? w - 1 : 0; }
void text(int16_t x, int8_t y, const char* s, bool big, uint8_t col = WHITE) {
  for (; *s; s++) {
    uint8_t w = glyphW(*s, big); if (!w) continue;
    for (uint8_t cx = 0; cx < w; cx++) for (uint8_t cy = 0; cy < (big ? 7 : 5); cy++) if (glyph[1 + cx] >> cy & 1) ab.drawPixel(x + cx, y + cy, col);
    x += w + 1;
  }
}
char tb[24];
const char* P(const char* s) { strcpy_P(tb, s); return tb; }
void textC(int16_t cx, int8_t y, const char* s, bool big) { text(cx - textW(s, big) / 2, y, s, big); }
void button(int16_t x, int8_t y, char c) { ab.fillCircle(x + 3, y + 3, 4, WHITE); char t[2] = { c, 0 }; text(x + 2, y + 1, t, false, BLACK); }   // a round button, 9 across, its letter dark in it
void secs(char* s, uint16_t t) { itoa(t / 10, s, 10); s += strlen(s); *s++ = '.'; *s++ = '0' + t % 10; *s++ = '^'; *s = 0; }   // tenths of a second as 52.3s (^ is the fonts' small s)
struct Save { uint16_t best; uint8_t tag, most; } save;    // the best score (tenths of a second; 0xFFFF: none yet), and the most diamonds in a run
bool bestStr() { if (save.best == 0xFFFF) return false; strcpy_P(tb, PSTR("BEST ")); secs(tb + 5, save.best); return true; }   // ("BEST 52.3" in tb, if there is one)

// ---------------------------------------------------------------- the game
enum { TITLE, HOWTO, PUSH, RIDE, CRASH, OVER, EXITING, DONE } state = TITLE;
bool brk;                                   // braking at the end: he's out of the cart, digging his heels in
bool bump; uint8_t shakeT;                 // bump: it hit the buffer stop at the end and bounced back (it rolls back to a stop: braking's quicker)
int16_t seenMoved; uint8_t popT;   // (the track moved up, as far as the drawing knows; how long the -1.0 shows by the diamond count)
uint8_t countT;                             // the 3 2 1 before the push (the clock waits for it)
float pushV;                                // how hard he's pushing
uint8_t stepF;
uint8_t noJump, hopT, timer;   // hopT: hopping into the cart (counts up, 0 when he's in)
bool newBest, newMost;
uint16_t frames;                                            // the clock: from the first push to the way out
uint16_t runT() { return frames / 6; }                      // (in tenths of a second)
uint16_t score() { uint16_t t = runT(), g = gold * 10; return t > g ? t - g : 0; }   // the score: the time, less a second for each diamond
uint8_t progress() { uint32_t p = (uint32_t)(distBase + cx) * 100 / EXIT_ABS; return p > 100 ? 100 : p; }
struct Spark { int16_t x, y; int8_t vx, vy; uint8_t t; } spark[8];   // (in quarters)
 uint8_t nSpark;   // sparks off the wheels when it lands
uint16_t sparkR = 1;
uint8_t sRnd(uint8_t n) { sparkR = sparkR * 2053 + 13849; return (sparkR >> 8) & (n - 1); }   // (n: a power of two)   // (its own dice: the track's dice must stay the track's, so it's the same every time)
void sparks(int8_t at = 0) {                               // at the wheels (or, braking, at his heels: at is where, from the cart)
  nSpark = 8;
  int16_t x = cx * 4, y = cy * 4 - 4;
  for (uint8_t i = 0; i < 8; i++) spark[i] = { (int16_t)(x + (at ? at + (i & 1) : i & 1 ? 5 : -5) * 4), y, (int8_t)((int8_t)sRnd(16) - 6), (int8_t)(-2 - (int8_t)sRnd(4)), (uint8_t)(8 + sRnd(8)) };
}
float cartAng;                                              // how far the cart is tipped (radians): it follows the rail, and in the air its flight
float camF, camY, camOff;                   // camF: the exact left edge of the view, so it scrolls smoothly; camOff: how far the cart is from it

// (all our own: a slide up for a jump, a sprung boing for a hop, a glassy tink for a diamond, a rail-rhythm fanfare for a record)
const uint16_t S_JUMP[] PROGMEM = { 330, 10, 415, 10, 523, 10, 659, 10, 831, 25, TONES_END };
const uint16_t S_LAND[] PROGMEM = { 200, 15, 120, 35, TONES_END };
const uint16_t S_BUMP[] PROGMEM = { 523, 15, 247, 25, 131, 40, 196, 20, 98, 70, TONES_END };   // (the buffer: a clank and a rattle)
const uint16_t S_CRASH[] PROGMEM = { 600, 40, 420, 40, 300, 50, 200, 60, 120, 140, TONES_END };
const uint16_t S_GOLD[] PROGMEM = { 2637, 20, 0, 15, 3136, 45, TONES_END };
const uint16_t S_HOP[] PROGMEM = { 262, 15, 392, 15, 330, 15, 494, 15, 440, 15, 659, 40, TONES_END };
const uint16_t S_BEST[] PROGMEM = { 587, 70, 0, 30, 587, 70, 0, 30, 740, 70, 880, 70, 0, 30, 988, 110, 880, 60, 1175, 320, TONES_END };

void start() {                              // at the mine's door, ready to push
  newTrack(TRACK_SEED); genTo(200); frames = 0; boost = 1; brk = bump = false;   // (rideStep speeds it up over the brink)
  cartAng = 0; cx = 24; cy = railAt(cx); vx = pushV = 0; stepF = 0; vy = gvy = 0; grounded = true; lastRail = cy; nSpark = 0; hopT = shakeT = 0;
  camOff = 24; camF = 0; camY = cy - 16; seenMoved = 0; popT = 0; countT = 181; state = PUSH;   // (181: the 3 beeps as it shows)
}

void push() {                               // mash A to push the cart along (B is jump): the faster you mash, the faster it goes
  genTo((int16_t)cx + 170);
  if (ab.justPressed(A_BUTTON)) { stepF ^= 1; pushV += 0.14f; if (pushV > 2.6f) pushV = 2.6f; snd.tone(220 + pushV * 160, 15); }
  pushV -= 0.006f; if (pushV < 0) pushV = 0;               // (the push fades if you stop)
  vx += (pushV - vx) * 0.06f;
  cx += vx; cy = railAt(cx); lastRail = cy;
  if (cx >= X_DROP - 6) {                                   // the brink: he hops in and over it goes, as fast as he was pushing
    state = RIDE; noJump = 20; hopT = 1; snd.tones(S_HOP);
  }
}

void most() { newMost = gold > save.most; if (newMost) save.most = gold; }   // (the most diamonds in one run: crashed or not, they were got)
void crash() { state = CRASH; timer = 70; snd.tones(S_CRASH); newBest = false; most(); if (newMost) FX::saveGameState(save); }

int16_t airTop;
void ride() {
  if (noJump) noJump--;
  fast = ab.currentButtonState & A_BUTTON;                            // (hold A: he tucks down and screams, and it goes faster)
  uint8_t ev = rideStep(ab.currentButtonState & B_BUTTON, ab.justPressed(B_BUTTON) && !noJump);
  if (ev & EV_JUMP) snd.tones(S_JUMP);
  int16_t h = (int16_t)cy + yMoved;                                            // (the cart's height, the same however far everything's been moved up)
  if (grounded && !(ev & EV_LAND)) airTop = h; else if (h < airTop) airTop = h;   // (the top of its flight)
  if (ev & EV_LAND) {                                                 // a big drop lands with a thump and sparks (a long way: the screen jolts too); a little one just clicks
    h -= airTop; if (h >= 14) { snd.tones(S_LAND); sparks(); if (h >= 30) shakeT = 6; } else snd.tone(700, 6);
  }
  if (ev & EV_GOLD) { snd.tones(S_GOLD); popT = 40; }
  if ((int32_t)(distBase + cx) >= (int32_t)EXIT_ABS) { state = EXITING; timer = 100; fast = false; }   // out into the daylight: now stop it
  if ((ev & EV_CLACK) && !snd.playing()) snd.tone(1800, 3);
  if (ev & EV_REBASE) { camF -= REBASE; for (uint8_t i = 0; i < nSpark; i++) spark[i].x -= REBASE * 4; }
  if (ev & EV_CRASH) crash();
}

void finish() {                                             // out the other side: the score, and the best kept
  uint16_t d = score(); newBest = d < save.best; most();
  if (newBest) save.best = d;
  if (newBest || newMost) { FX::saveGameState(save); snd.tones(S_BEST); }
  state = DONE; countT = 60;
}

// ---------------------------------------------------------------- drawing
// the view is zoomed in a little (5/4) and follows the cart up and down the mine: camY is the height at the middle of the screen
int16_t sy(float r) { return (int16_t)((r - camY) * 1.25f) + 34; }
int16_t sxOf(float wx) { return (int16_t)((wx - camF) * 1.25f + 0.5f); }
// the same in whole numbers, for the track (drawn a column at a time, so it has to be quick): in quarter pixels, in 16-bit
// numbers (the Arduboy is much quicker with those)
int16_t camFq, camYq, camF0; uint8_t camF5;                 // the view's left edge and its middle height, in quarters; and its whole and fifths
inline int16_t syI(uint8_t r) { return ((((int16_t)r << 2) - camYq) * 5 >> 4) + 34; }
inline int16_t sxI(int16_t wx) { return (((wx << 2) - camFq) * 5) >> 4; }
int8_t colY[128]; uint8_t colF[128]; int16_t colX0;        // the rail at each screen column this frame: its row (-128 = none) and flags
void prepCols() {
  int16_t wx = camF0, pw = -1; uint8_t f = camF5, m5 = wx % 5;
  for (uint8_t sx = 0; sx < 128; sx++) {                    // (work out the rail under each column once: 4/5 of a track pixel a column)
    uint8_t r = rh[wx & (RING - 1)];                        // (the rail in memory always covers the screen)
    int16_t y = r ? syI(r) : -128;
    colY[sx] = y < -100 || y > 120 ? -128 : y;
    colF[sx] = (wx != pw && m5 == 0) ? 1 : 0; pw = wx;
    f += 4; if (f >= 5) { f -= 5; wx++; if (++m5 == 5) m5 = 0; }
  }
}
inline int16_t wxCol(uint8_t sx) { return camF0 + (camF5 + 4 * sx) / 5; }

// quick drawing straight into the screen buffer: a pixel, and a vertical line a byte at a time
const uint8_t BIT[8] PROGMEM = { 1, 2, 4, 8, 16, 32, 64, 128 };
inline void px(int16_t x, int16_t y) { if ((uint16_t)x < 128 && (uint16_t)y < 64) ab.sBuffer[(y >> 3) * 128 + x] |= pgm_read_byte(BIT + (y & 7)); }
inline void pxB(int16_t x, int16_t y) { if ((uint16_t)x < 128 && (uint16_t)y < 64) ab.sBuffer[(y >> 3) * 128 + x] &= ~(1 << (y & 7)); }
void vline(int16_t x, int16_t y0, int16_t y1) {             // from row y0 to y1, both included
  if ((uint16_t)x >= 128) return;
  if (y0 < 0) y0 = 0; if (y1 > 63) y1 = 63; if (y0 > y1) return;
  uint8_t* b = ab.sBuffer + x;
  uint8_t p0 = y0 >> 3, p1 = y1 >> 3;
  static const uint8_t M0[8] PROGMEM = { 0xFF, 0xFE, 0xFC, 0xF8, 0xF0, 0xE0, 0xC0, 0x80 }, M1[8] PROGMEM = { 0x01, 0x03, 0x07, 0x0F, 0x1F, 0x3F, 0x7F, 0xFF };
  uint8_t m0 = pgm_read_byte(M0 + (y0 & 7)), m1 = pgm_read_byte(M1 + (y1 & 7));
  if (p0 == p1) { b[p0 * 128] |= m0 & m1; return; }
  b[p0 * 128] |= m0; for (uint8_t p = p0 + 1; p < p1; p++) b[p * 128] = 0xFF; b[p1 * 128] |= m1;
}

uint8_t hash8(int16_t n) { uint16_t h = (uint16_t)n * 40503u; h ^= h >> 7; return h ^ (h >> 8); }   // (a quick scramble: the same n, the same answer)

int16_t ex;                                                 // the screen column of the mine's doorway (daylight to the left of it)


// everything has depth: its far side is drawn DX right and DY up (a view from a little above and to the side)
const int8_t DX = 5, DY = -4;
const int8_t PX = 8, PY = -6;                // (a doorway's depth: from the front of its beam to the back, up and to the right like the far rail)

void hill(uint8_t sx, int16_t wx, int16_t y) {              // a column of the hillside outside: earth with pebbles in it, grass on top
  vline(sx, y + 4, 63);
  uint8_t g = hash8(wx * 3); if (g & 1) px(sx, y + 3); if ((g & 6) == 0) px(sx, y + 2);
  uint8_t h = hash8(wx * 11); if (h < 70) pxB(sx, y + 7 + h % 14); if (h < 20) pxB(sx + 1, y + 7 + h % 14);
}
void drawGround() {                                         // before the brink the rail lies on the ground: the hillside outside (solid:
  // it turns dark when the daylight is put in) and the mine's floor inside, down to the cliff at the brink
  int16_t xo = exitX();
  int16_t last = -128;
  if (xo < camF0 + 110) for (uint8_t sx = 0; sx < 128; sx++) {   // (and the hillside past the way out)
    int16_t y = colY[sx]; if (y == -128) y = last; else last = y;   // (past the end of the track the ground goes on, flat)
    if (y != -128 && sx >= sxOf(xo)) hill(sx, wxCol(sx), y);
  }
  if (camF0 > X_DROP) return;
  for (uint8_t sx = 0; sx < 128; sx++) {
    int16_t wx = wxCol(sx); if (wx >= X_DROP) break;
    int16_t y = colY[sx]; if (y == -128) continue;
    if (sx < ex) { hill(sx, wx, y); continue; }             // (the hillside: exactly the columns that get the daylight, which flips it dark)
    px(sx, y + 4);                                          // the floor's edge, and a few stones
    uint8_t h = hash8(wx * 7); if (h < 24) px(sx, y + 8 + (h & 31) % 22);   // (a stone here and there)
  }
  int16_t cl = sxI(X_DROP); uint8_t r = railAt(X_DROP - 1);
  if (r && cl > 0 && cl < 128) {                            // the cliff edge at the brink
    int16_t y = syI(r) + 4;
    for (int16_t yy = y; yy < 62; yy++) px(cl - ((yy * 7 >> 2) & 1) - (hash8(yy) & 1), yy);
  }
}

void drawRail(bool far) {                                   // a rail (near or far), and with the far one the ties across
  int8_t off = far ? DY : 0, dx = far ? DX : 0, prev = -128;
  if (far && colY[0] != -128) for (uint8_t x = 0; x < DX; x++) px(x, colY[0] + DY);   // (the far rail runs right to the left edge too)
  for (uint8_t sx = 0; sx < 128; sx++) {
    int8_t y = colY[sx];
    if (y != -128) {
      int16_t x = sx + dx, yy = y + off;
      int8_t dd = prev - y;
      if (prev == -128 || dd == 0 || dd > 3 || dd < -3) px(x, yy);
      else if (dd == 1 || dd == -1) { px(x, yy); px(x, yy + dd); }
      else { int8_t a = prev < y ? prev : y, b = prev < y ? y : prev; vline(x, a + off, b + off); }
      if (far && (colF[sx] & 1)) { px(sx, y + 1); px(sx + 1, y); px(sx + 2, y - 1); px(sx + 3, y - 1); px(sx + 4, y - 2); px(sx + 5, y - 3); }   // a tie across both rails
    }
    prev = y;
  }
}

void drawLegs(bool back) {                                  // the trestle: a row of legs behind, and in front the legs with cross beams
  for (int16_t wx = camF0 < 40 ? 0 : camF0 - 40; wx < camF0 + 106; wx++) {
    uint8_t leg = rl[wx & (RING - 1)]; if (!leg) continue;
    uint8_t r = rh[wx & (RING - 1)]; int16_t x = sxI(wx); int16_t y = syI(r);
    if (back) {
      int16_t t = y + 3 + DY < 0 ? 0 : y + 3 + DY;
      if (t < 62) vline(x + DX, t, 61);
      continue;
    }
    if (y + 3 < 62) { vline(x, y + 3, 61); vline(x + 1, y + 3, 61); }
    if ((wx & 127) < 12 && y + 12 < 60 && !(leg & 0x40)) FX::drawBitmap(x - 6, y + 3, FX_LANTERN, 0, dbmMasked);   // now and then a lantern hanging off a leg
    for (int16_t j = wx + 1; j <= wx + 40; j++) {           // a cross beam to the next leg, if the rail runs on unbroken to it
      uint8_t rj = rh[j & (RING - 1)]; if (!rj) break;
      if (!rl[j & (RING - 1)]) continue;
      int16_t y2 = syI(rj); int16_t nx = sxI(j);
      bool down = leg & 0x40;
      int16_t a = down ? y + 6 : y + 16, b = down ? y2 + 16 : y2 + 6;   // (each end under its own leg's rail)
      int16_t m = syI(rh[((wx + j) >> 1) & (RING - 1)]);        // (not where it'd poke up through the rail, in a dip)
      if (nx - x > 6 && a + b > m + m + 8) ab.drawLine(x + 1, a, nx, b);   // (the part below the screen is just cut off)
      break;
    }
  }
}

void drawUp() {                                             // the high road: two rails and the ties across, hung on chains from the roof
  if (!up.y) return;
  int16_t a = up.x0 > camF0 - 8 ? up.x0 : camF0 - 8, b = up.x1 < camF0 + 104 ? up.x1 : camF0 + 104; if (a >= b) return;
  int16_t y = syI(up.y), xa = sxI(a), xb = sxI(b);
  ab.drawFastHLine(xa + DX, y + DY, xb - xa); ab.drawFastHLine(xa, y, xb - xa);
  for (int16_t wx = a; wx < b; wx++) {
    int16_t x = sxI(wx);
    if (wx % 6 == 0) ab.drawLine(x, y + 1, x + DX, y + DY);             // a tie
    if ((wx - up.x0) % 40 == 8) for (int16_t yy = y - 1; yy >= 0; yy -= 2) px(x + 2, yy);   // a chain up to the roof
  }
}
void drawBridge() {                                        // the broken bridge: at each gap the rails hang down, snapped
  int16_t a = br.x0 > camF0 - 8 ? br.x0 : camF0 - 8, b = br.x1 < camF0 + 106 ? br.x1 : camF0 + 106;
  for (int16_t wx = a; wx < b; wx++) {
    uint8_t r = rh[wx & (RING - 1)], n = rh[(wx + 1) & (RING - 1)];
    if (!r == !n) continue;
    int8_t s = r ? 1 : -1; int16_t x = sxI(r ? wx : wx + 1), y = syI(r ? r : n);   // (s: which way the gap is)
    for (uint8_t k = 1; k < 6; k++) px(x + s * (k >> 1), y + k);
  }
}
void drawTrack() { drawLegs(true); drawRail(true); drawLegs(false); drawRail(false); drawUp(); drawBridge(); }   // back to front

// ---------------------------------------------------------------- outside: daylight up to the mine's door
bool skyClear(int16_t x0, int16_t y0, int16_t x1, int16_t y1) {   // is this box all sky? (things in the sky are drawn whole or not at all:
  for (int16_t y = y0 < 0 ? 0 : y0; y <= y1; y++)                    // no bits of a cloud left poking out beside the mountain)
    for (int16_t x = x0; x <= x1; x++) if ((uint16_t)x >= 128 || !(ab.sBuffer[(y >> 3) * 128 + x] >> (y & 7) & 1)) return false;
  return true;
}
void skyPx(int16_t x, int16_t y) {                         // a dark dot on the sky (only where it's daylight: never on the mountain)
  if ((uint16_t)x < 128 && (uint16_t)y < 64) { uint8_t& b = ab.sBuffer[(y >> 3) * 128 + x]; b &= ~(1 << (y & 7)); }
}
const uint8_t SUN[] PROGMEM = { 0x00, 0x02, 0x00, 0x00, 0x02, 0x00, 0x04, 0x00, 0x01, 0x08, 0x80, 0x00, 0x80, 0x0F, 0x00, 0x40, 0x10, 0x00, 0x20, 0x20, 0x00, 0x10, 0x40, 0x00, 0x10, 0x40, 0x00, 0x13, 0x40, 0x06, 0x10, 0x40, 0x00, 0x10, 0x40, 0x00, 0x20, 0x20, 0x00, 0x40, 0x10, 0x00, 0x80, 0x0F, 0x00, 0x08, 0x80, 0x00, 0x04, 0x00, 0x01, 0x00, 0x02, 0x00, 0x00, 0x02, 0x00 };   // the sun: a ring and its rays (19 across, 3 bytes a column)
const uint8_t CLOUD[] PROGMEM = { 0x00, 0x20, 0x58, 0x48, 0x44, 0x44, 0x44, 0x42, 0x42, 0x42, 0x41, 0x41, 0x41, 0x42, 0x42, 0x42, 0x44, 0x44, 0x48, 0x70, 0x00 };
void cloudB(int16_t x0, int16_t y0) {        // a puffy cloud outline: three bumps on a flat bottom
  if (!skyClear(x0 - 3, y0 - 8, x0 + 21, y0 + 2)) return;
  for (uint8_t k = 0; k < sizeof CLOUD; k++) {
    int16_t x = x0 - 1 + k;
    uint8_t b = pgm_read_byte(CLOUD + k);
    for (uint8_t r = 0; r < 7; r++) if (b >> r & 1) skyPx(x, y0 - 6 + r);
  }
}
void post(int16_t x, int16_t y0, int16_t y1, uint8_t w) {    // a timber: white with a dark edge, so it shows on the sky and in the dark
  ab.fillRect(x - 1, y0 - 1, w + 2, y1 - y0 + 3, BLACK); ab.fillRect(x, y0, w, y1 - y0 + 1, WHITE);
}
int16_t nearPost[2][4];                                    // the doorways' near posts: x, top, bottom, and whether to draw one this frame
void drawNearPosts() {
  for (uint8_t k = 0; k < 2; k++) if (nearPost[k][3]) {
    int16_t d = nearPost[k][0], top = nearPost[k][1], ry = nearPost[k][2]; nearPost[k][3] = 0;
    post(d - 1, top, ry + 3, 3); ab.drawFastVLine(d, top + 1, ry - top + 1, BLACK);   // (with its grain)
    post(d - 3, top - 7, top - 1, 7); ab.fillRect(d - 1, top - 1, 3, 2, WHITE);   // and the beam's end on top of it, square on
  }
}
void farPost(int16_t door, int16_t doorX, bool out) {       // a doorway's far post, drawn before the track, so it goes down behind it
  if (door < -20 || door > 150) return;
  int16_t ry = syI(railAt(doorX)); post(out ? door - PX - 3 : door + PX, ry - 28 + PY, ry + DY - 1, 3);   // (down to behind the far rail: the track hides its foot)
}
void drawOutside(int16_t door, int16_t doorX, bool out) {  // daylight on one side of a door in the mountain: the way in (sky to the
  // left) or the way out (sky to the right)
  int16_t lo = out ? (door < 0 ? 0 : door) : 0, hi = out ? 128 : (door > 128 ? 128 : door);
  if (hi <= lo) return;
  for (uint8_t p = 0; p < 8; p++) { uint8_t* b = ab.sBuffer + p * 128; for (int16_t x = lo; x < hi; x++) b[x] ^= 0xFF; }   // (it turns light)
  uint8_t r = railAt(doorX); int16_t ry = syI(r), top = ry - 26;
  // the sky reaches a little past the door up top, over the beam, as the mountain's face leans back, a little rough
  for (int16_t y = 0; y < top - 14; y++) {
    int16_t w = (top - 14 - y) / 2 + (hash8(y * 5) & 1) + ((y >> 2) & 1) + PX;
    for (int16_t x = out ? door - w : door; x < (out ? door : door + w); x++) if ((uint16_t)x < 128) ab.sBuffer[(y >> 3) * 128 + x] |= 1 << (y & 7);
  }
  ab.fillRect(out ? door - PX : door, top - 14, PX, 8, WHITE);   // (and down to the beam)
  int16_t sx = out ? 110 : 16;                              // the sun: so far away it stays put (the mountain slides over it), and a cloud nearer
  if (state != DONE) for (uint16_t k = 0; k < 19 * 24; k++) if (pgm_read_byte(SUN + k / 8) >> (k & 7) & 1) skyPx(sx - 9 + k / 24, 3 + k % 24);
  int16_t c0 = out ? 60 + (door - 128) / 4 : 32 - (int16_t)(camF / 4);
  if (state != DONE) cloudB(c0, 9);   // (no sun or cloud once the results are up: they would peek out round them)
  // the timber doorway: the far post (drawn already), the beam across, and the near post (after the cart: he passes behind it)
  int16_t g = door, m = out ? 2 * door - 1 : 0;              // (the way out is the way in mirrored: m flips it, x to m - x)
  // the beam across the top: a square timber, its end towards you on the near post, running back to the far post
  for (int8_t k = 0; k <= PX + 7; k++) {                    // (its top and side, a column at a time, edged dark)
    int16_t x = g - 3 + k, y0 = top - 7 + (k < PX ? k : PX) * PY / PX, y1 = top - 1 + (k > 6 ? k - 6 : 0) * PY / PX;
    if (out) x = m - x;
    ab.drawFastVLine(x, y0 - 1, y1 - y0 + 3, BLACK); ab.drawFastVLine(x, y0, y1 - y0 + 1, WHITE);
  }
  ab.drawLine(out ? m - g - 3 : g + 3, top - 7, out ? m - g - 3 - PX : g + 3 + PX, top - 7 + PY, BLACK);   // (the edge between its top and its side)
  ab.fillRect(out ? door - PX - 3 : g + PX, top + PY, 3, 1, WHITE);   // (sitting right on the far post: no seam)
  if (out) { int16_t b = sxI(doorX + BUF_X), y = syI(railAt(doorX + BUF_X - 2)); post(b, y - 9, y + 2, 4); post(b - 3, y - 7, y - 5, 10); }   // the buffer stop at the end of the track
  nearPost[out][0] = g - out; nearPost[out][1] = top; nearPost[out][2] = ry; nearPost[out][3] = 1;   // (the near post goes on after the cart: he passes behind it)
}

// ---------------------------------------------------------------- the cart and the miner
// (art/make_fx.py puts these on the FX chip) the miner's head (13x13 with a black edge round him, so he stands off the cart), calm and screaming, as a sprite with
// its mask (quick to draw); and his body for the push (two steps) and the hop in (art/body.py)
const uint8_t HOP_N = 16, HOP_OUT = 30;
void drawHead(int16_t x, int16_t y, uint8_t f) { FX::drawBitmap(x - 1, y - 1, FX_HEAD, f, dbmMasked); }
void drawMiner(int16_t hx, int16_t hy, uint8_t body, bool scream) {   // his body, his head on it, and his neck joining them up
  FX::drawBitmap(hx - 3, hy + 11, FX_BODY, body, dbmMasked); drawHead(hx, hy, scream);
  for (int8_t k = 3; k <= 6; k++) px(hx + k, hy + 11);
}
void drawNuggets() {
  if (state != OVER) for (uint8_t i = 0; i < 12; i++) if (nug[i].y) FX::drawBitmap(sxOf(nug[i].x) - 5, sy(nug[i].y) - 4, FX_GEM, 0, dbmMasked);   // (not behind the crash box: they would peek out over it)
}
bool screaming; int16_t headX, headY;

void drawCart() {                                           // the cart: a box seen a little from above and to the side
  float want;
  if (grounded && rAt(cx - 4) && rAt(cx + 4)) want = atan2((sy(rAt(cx + 4)) - sy(rAt(cx - 4))), 10.0f);
  else want = state == CRASH ? cartAng + 0.15f : atan2(vy * 1.25f, vx * 1.25f) * 0.6f;
  if (state != OVER) cartAng += (want - cartAng) * (grounded ? 0.5f : 0.15f);
  // the cart is drawn ahead of time at 48 tilts (on the FX chip: quick): its back, then the miner, then its front
  int8_t k = (int16_t)floor(cartAng * (CART_TILTS / 6.2832f) + 0.5f) % CART_TILTS; if (k < 0) k += CART_TILTS;
  float a = k * (6.2832f / CART_TILTS);
  int16_t c = round(cos(a) * 64), s = round(sin(a) * 64);
  int16_t x0 = sxOf(cx), y0 = sy(cy);
  auto X = [&](int8_t dx, int8_t dy) { return (int16_t)(x0 + ((dx * c - dy * s + 32) >> 6)); };   // (a point on the cart, turned with it)
  auto Y = [&](int8_t dx, int8_t dy) { return (int16_t)(y0 + ((dx * s + dy * c + 32) >> 6)); };
  // the miner: pushing from behind, hopping in, or sitting in the middle of the tub (his chin behind its front)
  int16_t seatX = X(0, -12) + DX / 2 - 6, seatY = Y(0, -12) + DY / 2 - 9;
  bool hopOver = false; uint8_t body = 2;
  int16_t ax = x0 - 18, ay = y0 - 22; int8_t n = -1;         // a hop: n sixteenths of the way from (ax, ay) to the seat, up over an arc
  if (brk && hopT) {                                        // hopping out at the end: he stands up in the tub, springs back over its rim, and lands crouched behind
    if (hopT <= 6) { headX = seatX; headY = seatY - hopT; }
    else if (hopT <= 22) { n = 22 - hopT; ax = x0 - 20; ay = y0 - 19; seatY -= 6; hopOver = true; }
    else { headX = x0 - 20; headY = y0 - 19; body = 3; }
  } else if (brk) { headX = x0 - 20; headY = y0 - 22; body = 4 + stepF; }   // digging his heels in, leaning back
  else if (state == PUSH) { headX = ax; headY = ay; body = stepF; }
  else if (hopT) { n = hopT; hopOver = n < 11; }           // hopping in
  else { headX = seatX; headY = seatY + (screaming ? 3 : 0); }   // (tucked down low when he's going fast)
  if (n >= 0) {
    static const uint8_t ARC[17] PROGMEM = { 0, 2, 5, 7, 8, 10, 11, 12, 12, 12, 11, 10, 8, 7, 5, 2, 0 };
    headX = ax + ((seatX - ax) * n >> 4); headY = ay + ((seatY - ay) * n >> 4) - pgm_read_byte(ARC + n);
  }
  bool behind = state == PUSH || (brk && (!hopT || hopT > 22)), inTub = hopT && !hopOver && !behind;
  if (behind) drawMiner(headX, headY, body, false);
  FX::drawBitmap(x0 - 22, y0 - 24, FX_CART_BACK, k, dbmMasked);
  if (inTub) drawMiner(headX, headY, 2, false);            // (dropping in, or standing up: his legs go down behind the front)
  else if (!behind && !hopOver) drawHead(headX, headY, screaming);
  FX::drawBitmap(x0 - 22, y0 - 24, FX_CART_FRONT, k, dbmMasked);
  if (hopOver) drawMiner(headX, headY, 2, false);           // (in the air, over the back of the cart)
}

void drawSparks() {
  for (uint8_t i = 0; i < nSpark; i++) {
    Spark& p = spark[i]; if (!p.t) continue;
    if (state != OVER) { p.t--; p.x += p.vx; p.y += p.vy; p.vy += p.t & 1; }
    ab.drawPixel(((p.x - camFq) * 5) >> 4, (((p.y - camYq) * 5) >> 4) + 34);
  }
}


void boxText(int16_t x, int8_t y, const char* s, bool big, bool right) {   // words on a dark patch, so they read over anything
  int16_t w = textW(s, big); if (right) x -= w;
  ab.fillRect(x - 2, y - 2, w + 4, (big ? 7 : 5) + 4, BLACK); text(x, y, s, big);
}

// ---------------------------------------------------------------- screens
void title() {                                              // the title screen (drawn ahead of time: art/title.py), and the best score
  FX::drawBitmap(0, 0, FX_TITLE, ab.audio.enabled(), dbmNormal);   // (two of it: sound off, sound on; the miner and his cart are in it)
  if (save.best != 0xFFFF) { text(TITLE_BL, TITLE_BY, P(PSTR("BEST")), false); secs(tb, save.best); text(TITLE_BX - textW(tb, false), TITLE_BY, tb, false); }   // (where title.py says)
  if (ab.justPressed(LEFT_BUTTON | RIGHT_BUTTON)) { ab.audio.toggle(); ab.audio.saveOnOff(); if (ab.audio.enabled()) snd.tone(880, 60); }   // (sound on or off)
  else if (ab.justPressed(B_BUTTON)) state = HOWTO;
}

void howTo() {                                              // the controls (the screen's a picture: art/controls.py)
  FX::drawBitmap(0, 0, FX_HOWTO, 0, dbmNormal);
  if (ab.frameCount % 80 < 50) button(HOWTO_BX, HOWTO_BY, 'B');   // (B PLAY: its button flashing slowly)
  if (ab.justPressed(B_BUTTON)) start();
}

void buttons(int8_t y) {
  button(22, y, 'A'); text(32, y + 1, P(PSTR("MENU")), false);
  P(PSTR("AGAIN")); uint8_t w = textW(tb, false); button(106 - w - 10, y, 'B'); text(106 - w, y + 1, tb, false);
  if (countT) countT--;                                    // (a moment first, so the last mash of the brakes doesn't skip it)
  else if (ab.justPressed(B_BUTTON)) start();
  else if (ab.justPressed(A_BUTTON)) state = TITLE;
}
void bestLine(int8_t y) {
  if (newBest) textC(64, y, P(PSTR("NEW BEST!")), false);
  else if (bestStr()) textC(64, y, tb, false);
  else y -= 7;                                              // (no best yet: the diamonds go up a line)
  if (newMost) P(PSTR("NEW BEST DIAMONDS!")); else { strcpy_P(tb, PSTR("BEST DIAMONDS ")); itoa(save.most, tb + 14, 10); }
  textC(64, y + 7, tb, false);
}
void overBox() {                                            // crashed: no time, just how far he got
  ab.fillRect(14, 4, 100, 56, BLACK); ab.drawRoundRect(14, 4, 100, 56, 3, WHITE);
  textC(64, 9, P(PSTR("CRASHED!")), true);
  itoa(progress(), tb, 10); strcat_P(tb, PSTR("% OF THE WAY")); textC(64, 19, tb, false);
  bestLine(29);
  buttons(46);
}
void doneBox() {                                            // made it out: the time, a second off for each diamond, the score
  ab.fillRect(14, 4, 100, 56, BLACK); ab.drawRoundRect(14, 4, 100, 56, 3, WHITE);
  strcpy_P(tb, PSTR("TIME ")); secs(tb + 5, runT()); textC(64, 7, tb, false);
  strcpy_P(tb, PSTR("DIAMONDS ")); itoa(gold, tb + 9, 10); strcat_P(tb, PSTR("  -")); secs(tb + strlen(tb), gold * 10); textC(64, 14, tb, false);
  strcpy_P(tb, PSTR("SCORE ")); secs(tb + 6, score()); textC(64, 21, tb, true);
  bestLine(31);
  buttons(46);
}

void setup() {
  ab.boot(); ab.flashlight(); ab.audio.begin(); ab.waitNoButtons();   // (no logo at power on)
  ab.setFrameRate(60); FX::begin(FX_DATA_PAGE, FX_SAVE_PAGE);
  if (!FX::loadGameState(save) || save.tag != 0x50) save = { 0xFFFF, 0x50, 0 };   // (0x50: the most diamonds kept too)
}

uint16_t frameN;
void loop() {
  if (!ab.nextFrame()) return;
  frameN++;
  ab.pollButtons();
  screaming = state == CRASH || (state == RIDE && fast);   // (he screams going fast, and when he crashes)
  if (state == TITLE) { title(); FX::display(CLEAR_BUFFER); return; }
  if (state == HOWTO) { howTo(); FX::display(CLEAR_BUFFER); return; }
  if (state == PUSH && countT) {                            // 3, 2, 1...
    countT--; if (countT % 60 == 0) snd.tone(countT ? 523 : 1047, countT ? 120 : 300);
  }
  else if (state == PUSH || state == RIDE || state == EXITING) frames++;   // (the clock runs till the cart's stopped: braking well saves time)
  if (state == PUSH) { if (!countT) push(); } else if (state == RIDE) ride();
  else if (state == EXITING) {                              // out in the daylight: mash A and he hops out and drags his feet to stop it
    if (ab.justPressed(A_BUTTON) && !bump) { if (!brk) { brk = true; hopT = 1; } else if (!hopT) { stepF ^= 1; vx -= 0.072f; sparks(-12); snd.tone(stepF ? 330 : 277, 35); shakeT = 6; } }   // (the first press: he hops out; then each press plants a heel)
    if (bump) { vx += 0.006f; if (vx >= 0) finish(); else rideStep(false, false); }   // (bounced back off the buffer: rolling back to a stop)
    else if (vx < 0.15f) finish();                          // stopped
    else if (exitX() + BUF_X - cx < 8) {                     // into the buffer stop at the end of the track: BANG, and back it bounces
      bump = true; vx = -vx * 0.45f; sparks(12); shakeT = 16; snd.tones(S_BUMP);
    }
    else if (rideStep(false, false) & EV_GOLD) { snd.tones(S_GOLD); popT = 40; }   // (the diamond by the buffer)
  }
  if (hopT && ++hopT > (brk ? HOP_OUT : HOP_N)) hopT = 0;
  if (brk && hopT == 7) snd.tones(S_HOP);                  // (hopping out: off he springs, and lands with a thump and a scuff)
  if (brk && hopT == 23) { sparks(-12); snd.tones(S_LAND); shakeT = 4; }
  if (yMoved != seenMoved) {                                // (deep down, everything was moved up: the view and the sparks go with it)
    int16_t d = yMoved - seenMoved; seenMoved = yMoved; camY -= d;
    for (uint8_t i = 0; i < nSpark; i++) spark[i].y -= d * 4;
  }
  // the view: the cart sits well to the left, so you can see a long way ahead (while he pushes, further in, with the
  // daylight behind him)
  if (state == PUSH || state == RIDE || state == EXITING) {
    camOff += ((state == RIDE ? 14 : state == EXITING ? 44 : 24) - camOff) * 0.03f;   // (out at the end: further in, so he has room to hop out behind)
    camF = cx - camOff; if (camF < 0) camF = 0;
    // up and down it follows the cart, but leans towards where the rail is going, so a drop (and the holes down it) is
    // seen before you get there. The cart always stays between a third and two thirds of the way down the screen
    float want;
    if (state == PUSH || exitX() - cx < 160) want = cy - (state == PUSH ? 16 : 6);   // (at the end, a bit higher: he gets out and stands beside it)   // (low on the screen: plenty of sky, a strip of ground, outside)
    else {
      float a = 0; uint8_t n = 0;
      for (uint8_t d = 30; d <= 90; d += 30) { uint8_t r = rAt(cx + d); if (r) { a += r; n++; } }
      float b = cy > lastRail ? cy : lastRail;              // (in a jump it stays with the rail he left, so the track stays in view)
      want = b + 4 + (n ? (a / n - b) * 0.5f : 0);
      for (uint8_t i = 0; i < 12; i++)                      // a diamond up ahead: look up a little so it's in view
        if (nug[i].y && nug[i].x > cx + 10 && nug[i].x < cx + 110 && nug[i].y < b - 18) { want = b - 8; break; }
      if (want > b + 8.8f) want = b + 8.8f; if (want < b - 8) want = b - 8;
    }
    camY += (want - camY) * (fabs(want - camY) > 6 && !hopT && state == RIDE ? 0.2f : 0.08f);   // (gently while he hops in)
    if (sy(cy) - 22 < 2 && !hopT) camY = cy - (2 + 22 - 34) / 1.25f;  // (a high jump never carries him off the top)
  }
  if (shakeT) camY += --shakeT & 1 ? 1.5f : -1.5f;          // (a jolt: each heel dug in, and the bang into the buffer)
  camFq = camF * 4; camYq = camY * 4; camF0 = (int16_t)camF; camF5 = (camF - camF0) * 5;
  ex = sxOf(X_ENT);
  prepCols(); drawGround(); farPost(ex, X_ENT, false); { int16_t xo = exitX(); farPost(sxOf(xo), xo, true); } drawTrack(); drawOutside(ex, X_ENT, false); { int16_t xo = exitX(); if (xo < camF0 + 140) drawOutside(sxOf(xo), xo, true); } drawNuggets(); drawCart(); drawNearPosts(); drawSparks();
  if (state == PUSH || (state == EXITING && !bump)) {      // the prompt (over the dark of the mine; and at the end, to stop)
    if (countT) { char t[2] = { (char)('1' + (countT - 1) / 60), 0 }; ab.fillRect(98, 2, 13, 11, BLACK); text(102, 4, t, true); }   // 3 2 1
    else if (frameN % 45 < 30) { ab.fillRect(80, 23, 44, 12, BLACK); text(83, 26, P(PSTR("MASH")), true); button(113, 25, 'A'); }   // go! (blinking steadily, up in the dark)
  }
  if (state == RIDE || state == CRASH || state == EXITING) {   // the clock, and the diamonds
    secs(tb, runT()); tb[strlen(tb) - 1] = 0; int16_t x = 8 + textW(tb, true);   // (the clock: no s, the s is for the scores)
    ab.fillRect(0, 53, popT ? x + 41 : gold ? x + 22 : x, 11, BLACK); text(4, 55, tb, true);   // (one dark strip behind it all, so nothing pokes through)
    if (gold) { FX::drawBitmap(x, 54, FX_GEM, 0, dbmMasked); itoa(gold, tb, 10); text(x + 12, 56, tb, false); }
    if (popT) { popT--; text(x + 25, 56, P(PSTR("-1.0")), false); }   // (a diamond just got: a second off, shown by the count for a moment)
  }
  if (state == CRASH) {
    P(PSTR("OOPS!")); boxText(64 - textW(tb, true) / 2, 4, tb, true, false);
    cy += 1.1f;                                             // (it tumbles away)
    if (!--timer) state = OVER;
  }
  if (state == OVER) overBox();
  if (state == DONE) doneBox();
  FX::display(CLEAR_BUFFER);
}
