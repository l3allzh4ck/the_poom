// PUCK THE DUCK - a game-show drop game for Arduboy FX, FX-C and POOM. The big art lives on the FX flash chip.
// Pick a lane, drop the puck and watch it fall down a tall board full of pegs, bumpers and bonuses, then into a prize slot.
// 3 pucks a game. The camera follows the puck down.
#include <Arduboy2.h>
#include <ArduboyTones.h>
#include "duck.h"
#include "board.h"
#include "fxdata.h"
Arduboy2Base ab;
ARDUBOY_NO_USB                             // saves ~3 KB, like most cart games (press reset to upload something else)
ArduboyTones snd(ab.audio.enabled);

// ---------------------------------------------------------------- text helpers (5x7 font), white on black
int16_t tx_, ty_; uint8_t tc_ = WHITE;
void at(int16_t x, int16_t y) { tx_ = x; ty_ = y; }
void pc(char c) {
  if (c == '{' || c == '}') {                                  // a round button with its letter
    int16_t x = tx_ + 4, y = ty_ + 3; uint8_t k = tc_, bg = tc_ == WHITE ? BLACK : WHITE;
    ab.fillCircle(x, y, 3, k); ab.drawFastHLine(x - 2, y - 3, 5, k); ab.drawFastHLine(x - 2, y + 3, 5, k);
    static const uint8_t AB[2][3] PROGMEM = { { 30, 5, 30 }, { 31, 21, 10 } };
    for (uint8_t i = 0; i < 3; i++) { uint8_t b = pgm_read_byte(&AB[c == '}'][i]); for (uint8_t j = 0; j < 5; j++) if (b >> j & 1) ab.drawPixel(x - 1 + i, y - 2 + j, bg); }
    tx_ += 9; return;
  }
  if (c == '[' || c == ']') {                                  // a d-pad key with an arrow
    uint8_t k = tc_, bg = tc_ == WHITE ? BLACK : WHITE; ab.fillRoundRect(tx_, ty_, 7, 7, 2, k);
    for (uint8_t i = 0; i < 3; i++) ab.drawFastVLine(c == '[' ? tx_ + 2 + i : tx_ + 4 - i, ty_ + 3 - i, 1 + 2 * i, bg);
    tx_ += 8; return;
  }
  uint8_t g = (c >= 32 && c <= 90) ? c - 32 : 0;
  uint8_t gl[5]; FX::readDataBytes(FX_FONT + g * 5, gl, 5);   // the font lives on the FX chip
  for (uint8_t i = 0; i < 6; i++, tx_++) {
    uint8_t b = i < 5 ? gl[i] : 0;
    for (uint8_t j = 0; j < 7; j++) if (b >> j & 1) ab.drawPixel(tx_, ty_ + j, tc_);
  }
}
void pp(PGM_P s) { char c; while ((c = pgm_read_byte(s++))) pc(c); }
uint8_t nlen(uint32_t v) { uint8_t n = 1; while (v >= 10) { v /= 10; n++; } return n; }
void pn(uint32_t v) { char b[10]; uint8_t n = 0; do { b[n++] = '0' + v % 10; v /= 10; } while (v); while (n) pc(b[--n]); }
uint8_t plen(PGM_P s) { uint8_t n = 0; while (pgm_read_byte(s + n)) n++; return n; }
void bigc(int16_t x, int16_t y, char c, uint8_t k) {          // a character blown up k times, with a black edge
  uint8_t g = c - 32, gl[5]; FX::readDataBytes(FX_FONT + g * 5, gl, 5);
  for (uint8_t pass = 0; pass < 2; pass++)
    for (uint8_t i = 0; i < 5; i++) { uint8_t b = gl[i];
      for (uint8_t j = 0; j < 7; j++) if (b >> j & 1) {
        if (pass == 0) ab.fillRect(x + i * k - 1, y + j * k - 1, k + 2, k + 2, BLACK);
        else ab.fillRect(x + i * k, y + j * k, k, k, WHITE); } }
}
void bigNum(int16_t cx, int16_t y, uint32_t v, uint8_t k) {   // a big centred number
  char b[10]; uint8_t n = 0; do { b[n++] = '0' + v % 10; v /= 10; } while (v);
  int16_t x = cx - (n * 6 * k - k) / 2; while (n) { bigc(x, y, b[--n], k); x += 6 * k; }
}
// tiny 3x5 digits and K for the prize slots
const uint8_t TINY[11][3] PROGMEM = { {31,17,31},{18,31,16},{29,21,23},{17,21,31},{7,4,31},{23,21,29},{31,21,29},{1,1,31},{31,21,31},{23,21,31},{31,4,27} };
void tinyStr(int16_t x, int16_t y, const char* s, uint8_t c) {
  for (; *s; s++, x += 4) { uint8_t g = *s == 'K' ? 10 : *s - '0';
    for (uint8_t i = 0; i < 3; i++) { uint8_t b = pgm_read_byte(&TINY[g][i]); for (uint8_t j = 0; j < 5; j++) if (b >> j & 1) ab.drawPixel(x + i, y + j, c); } }
}
uint16_t rs = 0xACE1;
uint16_t rnd() { if (!rs) rs = 0xACE1; rs ^= rs << 7; rs ^= rs >> 9; rs ^= rs << 8; return rs; }
float frnd() { return (rnd() & 1023) / 1023.0f; }           // 0..1


// ---------------------------------------------------------------- the board (board.h: 128 wide, BH tall, drawn 2x zoomed)
const uint16_t SLOTV[9] PROGMEM = { 1000, 2000, 8000, 0, 25000, 0, 8000, 2000, 1000 };
const char* const SLOTL[9] = { "1K", "2K", "8K", "0", "25K", "0", "8K", "2K", "1K" };
template <class T> T rd(const T* p) { T v; memcpy_P(&v, p, sizeof(T)); return v; }

// ---------------------------------------------------------------- game state
enum { S_TITLE, S_AIM, S_FALL, S_RESULT, S_FINAL, S_SOUND, S_TALK };
uint8_t st = S_TITLE; uint16_t tick, stT;
float px, py, vx, vy, maxY;
int16_t camI, camXI;                                          // the camera, in screen pixels
uint8_t lane, face = 1, dieMode, dieT, talkPage, talkN; float talkF;
uint32_t score, best, hitPts, slotPts;
uint8_t mult, slot, wallHits, inSlot, gold;
uint16_t progT;
uint32_t gateUsed; uint16_t tgtDown; uint8_t dotGot[(N_DOTS + 7) / 8], dotN;                          // bit masks
bool newBest;
float spinA[N_SPINS], spinV[N_SPINS]; uint8_t spinHit[N_SPINS];
uint8_t padUsed[N_SEGS], triFlash[N_TRIS], segFlash[N_SEGS], bumpFlash[N_BUMPS];
struct Pop { int16_t x, y; uint16_t v; uint8_t t; };
Pop pops[4]; uint8_t popI;
uint8_t shake; int8_t shOff;
struct Spark { int16_t x, y; int8_t vx, vy; uint8_t t; };    // quarter-pixel world units
Spark sparks[10];
void burst(int16_t x, int16_t y) { for (uint8_t i = 0; i < 10; i++) { uint16_t r = rnd(); sparks[i] = { (int16_t)(x * 4), (int16_t)(y * 4), (int8_t)((r & 15) - 8), (int8_t)(((r >> 4) & 15) - 12), (uint8_t)(20 + (r >> 8 & 15)) }; } }
void boom(int16_t x, int16_t y) { shake = 8; burst(x, y); }
PGM_P banner; uint16_t bannerV; uint8_t bannerT;
void pop(int16_t x, int16_t y, uint16_t v) { pops[popI] = { x, y, v, 45 }; popI = (popI + 1) & 3; }
void say(PGM_P s, uint16_t v) { banner = s; bannerV = v; bannerT = 75; }
void addPts(uint16_t v, int16_t x, int16_t y) { hitPts += v; pop(x, y, v); }

// sliders: bars gliding left and right on invisible rails (board.h: their row, centre, reach and speed)
uint8_t slideHit[N_SLIDES];
float slideA(uint8_t i) { return tick * (int16_t)pgm_read_word(&SLIDES[i].w) * 0.001f + i * 1.7f; }
float slideX(uint8_t i) { return (int16_t)pgm_read_word(&SLIDES[i].x) + (int16_t)pgm_read_word(&SLIDES[i].a) * sinf(slideA(i)); }


void newDrop() {
  dieMode = dieT = 0; px = 64; py = 10; vx = vy = 0; camI = 0; camXI = 64; maxY = 0; progT = 0;
  hitPts = 0; mult = 1; wallHits = 0; inSlot = 0; tgtDown = gateUsed = 0; bannerT = 0;
  for (uint8_t i = 0; i < 4; i++) pops[i].t = 0;
  memset(sparks, 0, sizeof(sparks)); memset(padUsed, 0, sizeof(padUsed)); shake = 0; shOff = 0; for (uint8_t k = 0; k < sizeof(dotGot); k++) dotGot[k] = k < (N_RAMPDOTS + 7) / 8 ? 0 : rnd() & rnd();   // a different scatter of candy every drop (about 3 in 4 are out; the rows on the ramps are all out)
  dotN = 0;
  gold = rnd() % N_FIELD;
  st = S_AIM; stT = 0;
}

// ---------------------------------------------------------------- physics
const float R = 3;                                            // the puck's radius
// bounce off a point (cx, cy) at distance m; returns the contact normal through nx/ny
bool contact(float cx, float cy, float m, float& nx, float& ny) {
  float dx = px - cx, dy = py - cy, d2 = dx * dx + dy * dy;
  if (d2 >= m * m) return false;
  float d = sqrtf(d2); if (d < 0.01f) { dx = 0; dy = -1; d = 1; }
  nx = dx / d; ny = dy / d; px = cx + nx * m; py = cy + ny * m; return true;
}
void respond(float nx, float ny, float e, float kick) {
  float vn = vx * nx + vy * ny;
  if (vn < 0) { vx -= (1 + e) * vn * nx; vy -= (1 + e) * vn * ny;
    float j = vn * (frnd() - 0.5f) * 1.1f; vx -= ny * j; vy += nx * j; }   // a rubber duck's lumpy shape: it glances off at odd angles
  vx += nx * kick; vy += ny * kick;
}
bool bounceOff(float cx, float cy, float rr, float e, float kick) {
  float nx, ny; if (!contact(cx, cy, R + rr, nx, ny)) return false;
  respond(nx, ny, e, kick); vx += (frnd() - 0.5f) * 0.2f; return true;
}
void segments() {
  int16_t ipx = (int16_t)px, ipy = (int16_t)py;
  for (uint8_t i = 0; i < N_SEGS; i++) {
    Seg s = SEGS[i];
    int16_t ylo = min(s.y1, s.y2) - 5, yhi = max(s.y1, s.y2) + 5, xlo = min(s.x1, s.x2) - 5, xhi = max(s.x1, s.x2) + 5;
    if (ipy < ylo || ipy > yhi || ipx < xlo || ipx > xhi) continue;
    float ex = s.x2 - s.x1, ey = s.y2 - s.y1, l2 = ex * ex + ey * ey;
    float t = ((px - s.x1) * ex + (py - s.y1) * ey) / l2; t = constrain(t, 0, 1);
    float nx, ny; if (!contact(s.x1 + ex * t, s.y1 + ey * t, R + 1, nx, ny)) continue;
    switch (s.t) {
      case 1: respond(nx, ny, 0.6f, segFlash[i] ? 0 : 1.3f); if (!segFlash[i]) { segFlash[i] = 12; shake = 5; addPts(75, px, py - 10); snd.tone(659, 15, 1319, 30); } break;   // slingshot
      case 4: respond(nx, ny, 0.4f, 0); break;
      case 2:                                                  // spring pad: land on it and it fires him back up the board (twice a drop)
        if (ny < -0.5f && padUsed[i] < 2) { padUsed[i]++; vy = -3.3f; vx = -vx; segFlash[i] = 14; boom(px, py); addPts(200, px, py - 10);
          static const char T[] PROGMEM = "BOING! +"; say(T, 200); snd.tone(262, 25, 523, 25, 1047, 80); }
        else respond(nx, ny, 0.5f, 0);
        break;
      default: respond(nx, ny, 0.1f, 0); vx *= 0.998f;                                                                         // ramp: roll along it
    }
  }
}
void triangles() {                                            // solid triangles (they all have the same shape)
  int16_t ipx = (int16_t)px, ipy = (int16_t)py;
  for (uint8_t i = 0; i < N_TRIS; i++) { Tri t = rd(&TRIS[i]); if (abs(ipx - t.x) > t.s + 5 || abs(ipy - t.y) > t.s + 5) continue;
    float dx = px - t.x, dy = py - (t.y - t.s), nx = 0.874f, ny = -0.486f;
    float d = dx * nx + dy * ny, dl = -dx * nx + dy * ny, db = py - (t.y + t.s * 0.8f);   // how far outside each side (right, left, base)
    if (dl > d) { d = dl; nx = -nx; } if (db > d) { d = db; nx = 0; ny = 1; }
    if (d >= R + 1) continue;
    px += nx * (R + 1 - d); py += ny * (R + 1 - d);                                     // push it out (even from inside)
    respond(nx, ny, 0.45f, 0); if (ny < 0 && dy < 2 && fabsf(vx) < 0.8f) vx += nx < 0 || (nx == 0 && px < t.x) ? -0.9f : 0.9f;   // always slide off, never sit on it
    if (!triFlash[i]) { triFlash[i] = 6; hitPts += 15; snd.tone(1568, 7); } }
}
void step() {
  float oy = py;
  vy += 0.062f; if (vy > 2.1f) vy = 2.1f; if (vy < -3.4f) vy = -3.4f;
  if (vx > 3.4f) vx = 3.4f; if (vx < -3.4f) vx = -3.4f;
  if (fabsf(vx) + fabsf(vy) > 2.2f) { px += vx * 0.5f; py += vy * 0.5f; segments(); triangles(); px += vx * 0.5f; py += vy * 0.5f; }
  else { px += vx; py += vy; }
  if (px < 3 + R) { px = 3 + R; vx = fabsf(vx) * 0.6f; wallHits++; }
  if (px > 124 - R) { px = 124 - R; vx = -fabsf(vx) * 0.6f; wallHits++; }
  segments(); triangles();
  int16_t ipx = (int16_t)px, ipy = (int16_t)py;
  for (uint8_t i = 0; i < N_PEGS; i++) {
    P2 p = rd(&PEGS[i]); if (abs(ipy - p.y) > 7 || abs(ipx - p.x) > 7) continue;
    bool g = i == gold;
    if (bounceOff(p.x, p.y, g ? 3 : i >= N_FIELD ? 4 : 2, 0.62f, 0)) {   // (the pegs from N_FIELD on are the rounded nubs on the walls)
      if (g) { boom(p.x, p.y); gold = 255; addPts(1000, p.x, p.y - 8); static const char T[] PROGMEM = "GOLDEN PEG +"; say(T, 1000); snd.tone(1568, 50, 2093, 50, 2637, 140); }
      else { hitPts += 10; snd.tone(1319 + (rnd() & 255), 6); }
    }
  }
  for (uint8_t i = 0; i < N_DOTS; i++) { if (dotGot[i >> 3] >> (i & 7) & 1) continue; P2 d = DOTS[i]; if (abs(ipy - d.y) > 5) continue;
    float dx = px - d.x, dy = py - d.y; if (dx * dx + dy * dy < 20) { dotGot[i >> 3] |= 1 << (i & 7); dotN++; addPts(100, d.x, d.y - 8); snd.tone(1568, 20, 2093, 30); } }
  for (uint8_t i = 0; i < N_BUMPS; i++) { P2 b = BUMPS[i]; if (abs(ipy - b.y) > 10 || abs(ipx - b.x) > 10) continue; if (bounceOff(b.x, b.y, 6, 0.8f, 0.9f)) { bumpFlash[i] = 8; shake = 4; vx += px >= b.x ? 0.7f : -0.7f; burst(px, py); addPts(50, b.x, b.y - 14); snd.tone(523, 15, 262, 35); } }
  for (uint8_t i = 0; i < N_SPINS; i++) { P2 s = rd(&SPINS[i]); if (abs(ipy - s.y) > 11 || abs(ipx - s.x) > 11) continue;
    float nx, ny; if (contact(s.x, s.y, R + 7, nx, ny)) { respond(nx, ny, 0.4f, 0);
      float d = (vx * -ny + vy * nx) >= 0 ? 1 : -1;               // the way the puck pushes it round
      spinV[i] += d * 0.12f; float w = spinV[i] * 4; vx += -ny * w; vy += nx * w;   // paddles carry it along
      if (!spinHit[i]) { spinHit[i] = 20; addPts(50, s.x, s.y - 16); snd.tone(587, 15, 880, 25); } } }
  for (uint8_t i = 0; i < N_SLIDES; i++) { int16_t y = pgm_read_word(&SLIDES[i].y); if (abs(ipy - y) > 8) continue;   // a slider: bounces it, and flings it the way it's going
    float x = slideX(i), nx, ny;
    if (contact(constrain(px, x - 7, x + 7), y, R + 2.5f, nx, ny)) {
      float v = (int16_t)pgm_read_word(&SLIDES[i].a) * (int16_t)pgm_read_word(&SLIDES[i].w) * 0.001f * cosf(slideA(i));   // (how fast the bar is moving)
      respond(nx, ny, 0.75f, 0.5f); vx += v * 0.9f;
      if (!slideHit[i]) { slideHit[i] = 12; addPts(25, px, py - 10); snd.tone(392, 25); } } }
  for (uint8_t i = 0; i < N_BOXES; i++) { P2 b = rd(&BOXES[i]); if (abs(ipy - b.y) > 8 || abs(ipx - b.x) > 14) continue;   // drop-target banks: 3 targets each
    for (uint8_t k = 0; k < 3; k++) { uint8_t bit = i * 3 + k; if (tgtDown >> bit & 1) continue; int16_t tx = b.x - 7 + k * 7;
      float cx = constrain(px, tx - 2, tx + 2), cy = constrain(py, b.y - 2, b.y + 2), nx, ny;
      if (contact(cx, cy, R, nx, ny)) { respond(nx, ny, 0.6f, 0.3f); tgtDown |= 1 << bit; addPts(100, tx, b.y - 12); snd.tone(988, 25);
        if ((tgtDown >> (i * 3) & 7) == 7) { boom(b.x, b.y); mult *= 2; hitPts += 1000; static const char T[] PROGMEM = "TARGETS! X"; say(T, mult); snd.tone(659, 50, 784, 50, 1047, 140); } } } }
  for (uint8_t i = 0; i < N_GATES; i++) if (!(gateUsed >> i & 1)) { Gate g = rd(&GATES[i]);
    if (oy < g.y && py >= g.y && px > g.x1 && px < g.x2) { gateUsed |= 1UL << i; addPts(g.pts, (g.x1 + g.x2) / 2, g.y - 14); snd.tone(1047, 30, 1319, 50); } }
  if (py > SLOT_Y - 6) for (uint8_t i = 1; i < 9; i++) { int16_t x = 1 + i * 14;
    if (py < SLOT_Y) bounceOff(x, SLOT_Y, 1, 0.4f, 0);
    else if (fabsf(px - x) < R + 1) { px = x + (px < x ? -(R + 1) : (R + 1)); vx = -vx * 0.4f; } }
  // never get stuck: if it hasn't made progress down the board for 4 s, give it a shove
  if (py > maxY + 2) { maxY = py; progT = 0; }
  else if (++progT > 180) { progT = 0; vy = -0.5f; vx = px < 64 ? 1.6f : -1.6f; maxY = py; }
}

// ---------------------------------------------------------------- drawing: 2x zoom, the camera follows the puck both ways
int16_t sx(float x) { return (int16_t)(x * 2) - camXI; }
int16_t sy(float y) { return (int16_t)(y * 2) - camI + shOff; }
int16_t sx(int16_t x) { return (x << 1) - camXI; }
int16_t sy(int16_t y) { return (y << 1) - camI + shOff; }
bool onScreen(int16_t y, int16_t m) { int16_t s = sy(y); return s > -m && s < 64 + m; }
void follow(uint8_t k) {                                      // the camera eases toward the puck (1/k of the way each frame)
  int16_t tx = constrain((int16_t)(px * 2) - 64, 0, 128), ty = constrain((int16_t)(py * 2) - 26, 0, BH * 2 - 64);
  camXI += (tx - camXI) / k; camI += (ty - camI) / k;
}
void peg(int16_t x, int16_t y) { ab.fillCircle(x, y, 3, WHITE); ab.drawPixel(x - 1, y - 1, BLACK); ab.drawPixel(x - 2, y, BLACK); }
bool clip(int16_t& x1, int16_t& y1, int16_t& x2, int16_t& y2) {   // cut a line down to the screen, so we don't walk pixels nobody sees
  int16_t* P[2][4] = { { &x1, &x2, &y1, &y2 }, { &y1, &y2, &x1, &x2 } };
  for (uint8_t pass = 0; pass < 2; pass++) {
    int16_t &a1 = *P[pass][0], &a2 = *P[pass][1], &b1 = *P[pass][2], &b2 = *P[pass][3], lo = pass ? -6 : -2, hi = pass ? 69 : 129;
    if ((a1 < lo && a2 < lo) || (a1 > hi && a2 > hi)) return false;
    for (uint8_t e = 0; e < 2; e++) {
      int16_t &a = e ? a2 : a1, &b = e ? b2 : b1, ao = e ? a1 : a2, bo = e ? b1 : b2, lim = a < lo ? lo : a > hi ? hi : a;
      if (lim != a) { b += (int32_t)(bo - b) * (lim - a) / (ao - a); a = lim; }
    }
  }
  return true;
}
void thick(int16_t x1, int16_t y1, int16_t x2, int16_t y2, uint8_t w) {   // a line w pixels thick (sideways for steep lines, so they look as bold)
  if (!clip(x1, y1, x2, y2)) return; bool st = abs(y2 - y1) > abs(x2 - x1);
  for (int8_t k = -(w / 2); k < w - w / 2; k++) ab.drawLine(x1 + (st ? k : 0), y1 + (st ? 0 : k), x2 + (st ? k : 0), y2 + (st ? 0 : k), WHITE); }
void drawSeg(uint8_t i) {
  Seg s = SEGS[i];
  if (!onScreen(min(s.y1, s.y2), 10) && !onScreen(max(s.y1, s.y2), 10) && !(sy(min(s.y1, s.y2)) < 0 && sy(max(s.y1, s.y2)) > 64)) return;
  int16_t x1 = sx(s.x1), y1 = sy(s.y1), x2 = sx(s.x2), y2 = sy(s.y2);
  switch (s.t) {
    case 1: {                                                  // slingshot: a fat rubber band with a glint
      thick(x1, y1, x2, y2, segFlash[i] ? 6 : 4);
      if (!segFlash[i]) { int16_t k = (tick / 2) % 16; ab.drawPixel(x1 + (x2 - x1) * k / 16, y1 + (y2 - y1) * k / 16, BLACK); }
      ab.fillCircle(x1, y1, 2, WHITE); ab.fillCircle(x2, y2, 2, WHITE); break; }
    case 4: ab.fillRect(x1 - 1, y1, 3, y2 - y1, WHITE); ab.fillCircle(x1, y1, 2, WHITE); break;   // post
    case 2: {                                                  // spring pad: a plate on a coiled spring (squashed when it fires; just the plate once used up)
      int16_t h = segFlash[i] > 7 ? 2 : 6;
      ab.fillRoundRect(x1 - 1, y1 - 1, x2 - x1 + 3, 3, 1, WHITE);
      if (padUsed[i] < 2) { ab.drawLine(x1 + 3, y1 + 2, x2 - 3, y1 + 2 + h / 2, WHITE); ab.drawLine(x2 - 3, y1 + 2 + h / 2, x1 + 3, y1 + 2 + h, WHITE);
        ab.fillRect(x1 + 1, y1 + 3 + h, x2 - x1 - 1, 2, WHITE); } break; }
    default: {                                                 // ramp track: thick rail with ties underneath
      thick(x1, y1, x2, y2, 4);
      int16_t dx = x2 - x1, dy = y2 - y1, n = max(abs(dx), abs(dy)) / 6;
      for (int16_t k = 1; k < n; k++) { int16_t x = x1 + dx * k / n, y = y1 + dy * k / n; if (x >= 0 && x < 128 && y > -6 && y < 64) ab.drawFastVLine(x, y + 2, 3, WHITE); }
    }
  }
}
void drawBoard() {
  int16_t wl = sx(2), wr = sx(125);                            // walls with running lights
  if (wl > -4) { ab.fillRect(wl - 4, 0, 4, 64, WHITE); for (int16_t y = (camI / 8) * 8; y < camI + 64; y += 8) if (((y / 8 + tick / 6) % 3) == 0) ab.fillRect(wl - 3, y - camI + 2, 2, 3, BLACK); }
  if (wr < 132) { ab.fillRect(wr + 1, 0, 4, 64, WHITE); for (int16_t y = (camI / 8) * 8; y < camI + 64; y += 8) if (((y / 8 + tick / 6) % 3) == 1) ab.fillRect(wr + 2, y - camI + 2, 2, 3, BLACK); }
  if (camI < 72) {                                              // the drop stage: a bulb marquee, curtains and numbered lanes
    for (int16_t x = 4; x < 124; x += 4) { int16_t X = sx(x); if (X < -4 || X > 132) continue; bool on = ((x / 4 + tick / 5) % 3) == 0;
      ab.fillRect(X - 1, sy(1) - 1, 3, 3, WHITE); if (!on) ab.drawPixel(X, sy(1), BLACK); }
    ab.drawFastHLine(sx(3), sy(3), 244, WHITE);
    for (uint8_t s2 = 0; s2 < 2; s2++) for (uint8_t k = 0; k < 4; k++) {     // curtains, gathered at the sides
      int16_t len = 34 - k * 7, x = s2 ? sx(124) - 2 - k * 4 : sx(3) + 2 + k * 4;
      for (int16_t y = 0; y < len; y++) ab.drawPixel(x + (s2 ? 1 : -1) * (int16_t)(y * y / 90), sy(4) + y, WHITE);
      ab.drawPixel(x + (s2 ? 1 : -1) * (len * len / 90), sy(4) + len, WHITE); }
    for (uint8_t i = 0; i <= 6; i++) { int16_t x = sx(4 + i * 20);   // the drop chutes: rails with rivets
      ab.fillRect(x - 1, sy(6), 3, 24, WHITE); ab.drawFastVLine(x, sy(6) + 1, 22, BLACK);
      for (int16_t y = sy(6) + 3; y < sy(18); y += 6) ab.drawPixel(x, y, WHITE); }
    for (uint8_t i = 0; i < 6; i++) { int16_t x = sx(14 + i * 20), y = sy(22); bool sel = st == S_AIM && i == lane;   // numbered lamps
      ab.drawCircle(x, y, 6, WHITE); if (sel) ab.fillCircle(x, y, 5, (tick & 8) ? WHITE : BLACK); ab.fillCircle(x, y, 4, sel ? WHITE : BLACK);
      char b[2] = { char('1' + i), 0 }; tinyStr(x - 1, y - 2, b, sel ? BLACK : WHITE); }
    if (st == S_AIM) {                                           // a bouncing arrow under the duck
      int16_t x = sx(px), y = sy(py);
      int16_t ay = y + 9 + ((tick >> 3) & 1); for (int8_t k = 0; k < 4; k++) ab.drawFastHLine(x - 3 + k, ay + k, 7 - 2 * k, WHITE);
    }
  }
  for (uint8_t i = 0; i < N_DOTS; i++) { if (dotGot[i >> 3] >> (i & 7) & 1) continue; P2 d = DOTS[i]; if (!onScreen(d.y, 6)) continue;
    int16_t x = sx(d.x), y = sy(d.y); ab.fillCircle(x, y, 2, WHITE); ab.drawFastVLine(x - 4, y - 2, 5, WHITE); ab.drawFastVLine(x + 4, y - 2, 5, WHITE); ab.drawFastHLine(x - 4, y, 9, WHITE); }   // a wrapped candy
  for (uint8_t i = 0; i < N_SEGS; i++) drawSeg(i);
  for (uint8_t i = 0; i < N_TRIS; i++) { Tri t = rd(&TRIS[i]); if (!onScreen(t.y, 20)) continue;
    int16_t x = sx(t.x), y = sy(t.y), s = t.s * 2, ay = y - s, by = y + s * 4 / 5, w = triFlash[i] ? 5 : 3;
    thick(x, ay, x + s, by, w); thick(x - s, by, x, ay, w); thick(x - s, by, x + s, by, 3); }
  for (uint8_t i = 0; i < N_GATES; i++) { Gate g = rd(&GATES[i]); if (!onScreen(g.y, 20)) continue;
    int16_t x1 = sx(g.x1), x2 = sx(g.x2), y = sy(g.y), cx = (x1 + x2) / 2;
    if (gateUsed >> i & 1) { for (int16_t x = x1 + 3; x < x2 - 1; x += 2) ab.drawPixel(x, y, WHITE); }
    else { for (int16_t x = x1 + 2 + (tick / 4) % 4; x < x2 - 1; x += 4) ab.drawFastHLine(x, y, 2, WHITE);
      char b[6]; uint8_t n = 0; uint16_t v = g.pts; do { b[n++] = '0' + v % 10; v /= 10; } while (v); char t[6]; for (uint8_t k = 0; k < n; k++) t[k] = b[n - 1 - k]; t[n] = 0;
      tinyStr(cx - (n * 4 - 1) / 2, y - 9, t, WHITE); } }
  for (uint8_t i = 0; i < N_PEGS; i++) { P2 p = rd(&PEGS[i]); if (!onScreen(p.y, 8)) continue; int16_t x = sx(p.x), y = sy(p.y); if (x < -8 || x > 136) continue;
    if (i == gold) { ab.fillCircle(x, y, 6, WHITE); ab.drawCircle(x, y, 3, BLACK);
      uint8_t k = (tick >> 2) & 3; int8_t d = 7 + k; if (k < 3) { ab.drawFastHLine(x - d, y, 2, WHITE); ab.drawFastHLine(x + d - 1, y, 2, WHITE); ab.drawFastVLine(x, y - d, 2, WHITE); ab.drawFastVLine(x, y + d - 1, 2, WHITE); } }
    else if (i >= N_FIELD) ab.fillCircle(x, y, 8, WHITE);   // a nub on the wall
    else peg(x, y); }
  for (uint8_t i = 0; i < N_BUMPS; i++) { P2 b = BUMPS[i]; if (!onScreen(b.y, 16)) continue; int16_t x = sx(b.x), y = sy(b.y);
    if (bumpFlash[i]) { ab.fillCircle(x, y, 14, WHITE); ab.fillCircle(x, y, 5, BLACK); }
    else { ab.drawCircle(x, y, 12, WHITE); ab.drawCircle(x, y, 11, WHITE); ab.drawCircle(x, y, 8, WHITE);
      if (tick & 16) { ab.drawFastHLine(x - 5, y, 11, WHITE); ab.drawFastVLine(x, y - 5, 11, WHITE); } else { ab.drawLine(x - 4, y - 4, x + 4, y + 4, WHITE); ab.drawLine(x - 4, y + 4, x + 4, y - 4, WHITE); } } }
  for (uint8_t i = 0; i < N_SLIDES; i++) { int16_t ry = pgm_read_word(&SLIDES[i].y); if (!onScreen(ry, 8)) continue;   // sliders: a fat striped bar
    int16_t x = sx(slideX(i)), y = sy(ry);
    if (slideHit[i]) ab.fillRoundRect(x - 17, y - 4, 34, 9, 4, WHITE);
    else { ab.fillRoundRect(x - 16, y - 3, 32, 7, 3, WHITE); for (int8_t k = -10; k <= 10; k += 5) ab.drawLine(x + k - 1, y + 2, x + k + 1, y - 2, BLACK); } }
  for (uint8_t i = 0; i < N_SPINS; i++) { P2 s = rd(&SPINS[i]); if (!onScreen(s.y, 18)) continue; int16_t x = sx(s.x), y = sy(s.y);
    ab.drawCircle(x, y, 6, WHITE); ab.drawCircle(x, y, 5, WHITE); ab.fillCircle(x, y, spinHit[i] ? 4 : 1, WHITE);          // a paddle wheel: hub and six paddles
    for (uint8_t k = 0; k < 6; k++) { float a = spinA[i] + k * 1.0472f, c = cosf(a), s2 = sinf(a);
      int16_t ax = x + (int16_t)(6 * c), ay = y + (int16_t)(6 * s2), ex = x + (int16_t)(15 * c), ey = y + (int16_t)(15 * s2);
      thick(ax, ay, ex, ey, 3); } }
  for (uint8_t i = 0; i < N_BOXES; i++) { P2 b = rd(&BOXES[i]); if (!onScreen(b.y, 12)) continue;
    int16_t y = sy(b.y); bool all = (tgtDown >> (i * 3) & 7) == 7;
    ab.fillRect(sx(b.x - 11), y + 6, 44, 2, WHITE);                                         // the base rail
    for (uint8_t k = 0; k < 3; k++) { int16_t x = sx(b.x - 7 + k * 7) - 4;
      if (tgtDown >> (i * 3 + k) & 1) ab.drawRect(x, y + 3, 9, 3, WHITE);                       // knocked down
      else { ab.fillRect(x, y - 5, 9, 11, WHITE); ab.drawFastHLine(x + 2, y - 1, 5, BLACK); ab.drawFastHLine(x + 2, y + 1, 5, BLACK); } }
    if (all && (tick & 8)) ab.drawRoundRect(sx(b.x - 12), y - 9, 50, 18, 3, WHITE); }
  if (onScreen(SLOT_Y + 12, 40)) {                             // the prize slots
    int16_t y = sy(SLOT_Y), yb = sy(BH - 1);
    for (uint8_t i = 1; i < 9; i++) { int16_t x = sx(1 + i * 14); ab.fillRect(x - 1, y, 3, yb - y, WHITE); peg(x, y); }
    ab.fillRect(sx(1), yb, 256, 2, WHITE);
    for (uint8_t i = 0; i < 9; i++) { const char* l = SLOTL[i]; uint8_t n = strlen(l); int16_t cx = sx(8 + i * 14), x = cx - n * 3;
      if (x < -20 || x > 140) continue; bool hot = i == 4 && (tick & 16);
      if (hot) ab.fillRect(cx - 12, yb - 22, 25, 11, WHITE);
      tc_ = hot ? BLACK : WHITE; for (uint8_t k = 0; k < n; k++) { at(x + k * 6, yb - 20); pc(l[k]); } tc_ = WHITE; }
  }
}
bool faceL;                                                   // the rubber duck looks the way it's going
void drawPuck(int16_t x, int16_t y) {
  if (vx < -0.2f) faceL = true; else if (vx > 0.2f) faceL = false;
  for (uint8_t c = 0; c < DUCK_W; c++) { uint8_t sc = faceL ? DUCK_W - 1 - c : c;
    for (uint8_t j = 0; j < DUCK_H; j++) if (pgm_read_byte(DUCK + (j >> 3) * DUCK_W + sc) >> (j & 7) & 1) ab.drawPixel(x - 7 + c, y - 6 + j, WHITE); }
}
void drawHud() {
  if (camI < 24) return;                                       // (not over the lane lamps at the top)
  uint32_t v = score + hitPts; ab.fillRect(0, 0, nlen(v) * 6 + 3, 10, BLACK); at(2, 2); pn(v);
  if (mult > 1) { ab.fillRect(106, 0, 22, 10, BLACK); at(108, 2); pc('X'); pn(mult); }
}
void drawPops() {
  for (uint8_t i = 0; i < 4; i++) if (pops[i].t) { Pop& p = pops[i]; p.t--; if (p.t & 1) p.y--;
    int16_t w = (nlen(p.v) + 1) * 6, x = constrain(sx(p.x) - w / 2, 2, 126 - w), y = sy(p.y); ab.fillRect(x - 1, y - 1, (nlen(p.v) + 1) * 6 + 1, 9, BLACK); at(x, y); pc('+'); pn(p.v); }
  if (bannerT) { bannerT--; uint8_t n = plen(banner) + (bannerV ? nlen(bannerV) : 0); int16_t w = n * 6 + 6, x = 64 - w / 2;
    ab.fillRoundRect(x, 11, w, 11, 3, WHITE); tc_ = BLACK; at(x + 3, 13); pp(banner); if (bannerV) pn(bannerV); tc_ = WHITE; }
}
void title() {
  FX::drawBitmap(0, 0, FX_TITLE, (tick & 127) < 6 ? 3 : (tick & 128) ? 1 + ((tick >> 3) & 1) : 0, dbmMasked);   // he waves now and then (wings down between), and blinks
  { char b[8]; uint8_t k = 7; uint32_t v = best; b[7] = 0; do { b[--k] = '0' + v % 10; v /= 10; } while (v); tinyStr(85, 48, b + k, WHITE); }   // the high score, small (BEST is in the picture)
  if (tick & 32) { at(67, 55); static const char T[] PROGMEM = "PRESS }"; pp(T); }   // lined up with BEST above it
  if (tick > 20 && ab.justPressed(B_BUTTON)) { st = S_SOUND; stT = 0; snd.tone(523, 60, 784, 120); }
}
void soundScreen() {                                          // sound on or off (up / down), then B
  FX::drawBitmap(2, 2, FX_DUCK, 0, dbmMasked);
  FX::drawBitmap(52, 0, FX_SOUND, 0, dbmMasked);              // SOUND / ON / OFF in the logo's font
  bool on = ab.audio.enabled();
  { int16_t x = 52 + (on ? SND_ON_X : SND_OFF_X) - 5, y = (on ? SND_ON_Y : SND_OFF_Y) - 3, w = (on ? SND_ON_W : SND_OFF_W) + 10;
    ab.drawRoundRect(x, y, w, SND_H + 6, 3, WHITE); if (tick & 16) ab.drawRoundRect(x - 2, y - 2, w + 4, SND_H + 10, 4, WHITE); }   // the choice, in a pulsing frame
  if (ab.justPressed(UP_BUTTON) && !on) { ab.audio.on(); snd.tone(880, 60); }
  if (ab.justPressed(DOWN_BUTTON) && on) { snd.noTone(); ab.audio.off(); }   // stop any note first, so switching off can't click
  if (stT > 10 && ab.justPressed(B_BUTTON)) { ab.audio.saveOnOff(); st = S_TALK; stT = 0; talkPage = talkN = 0; }
}
// Puck explains the game in a speech bubble, typed out a letter at a time
const char TALK1[] PROGMEM = "WELCOME TO\nTHE SHOW!\n\nI'M PUCK\nTHE DUCK!";
const char TALK2[] PROGMEM = "DROP ME IN\nAND I'LL\nBOUNCE TO\nPRIZES!\nGOOD LUCK!";
void talkScreen() {
  PGM_P t = talkPage ? TALK2 : TALK1; uint8_t len = strlen_P(t);
  bool open = talkN >= len;                                // his bill opens on each vowel as it's typed (and the letter after), shut between: it moves with the words
  for (uint8_t k = talkN > 1 ? talkN - 2 : 0; k < talkN; k++) { char c = pgm_read_byte(t + k); if (c == 'A' || c == 'E' || c == 'I' || c == 'O' || c == 'U') open = true; }
  FX::drawBitmap(2, 2, FX_DUCK, !open + (stT & 16 ? 2 : 0), dbmMasked);   // (and his wing wiggles)
  ab.fillRoundRect(50, 2, 76, 60, 6, WHITE); ab.fillRoundRect(52, 4, 72, 56, 5, BLACK);
  ab.drawLine(50, 26, 44, 30, WHITE); ab.drawLine(44, 30, 50, 34, WHITE);              // the tail, pointing at his beak
  if (talkN < len) { talkF += 0.65f; if (talkF >= 1) { talkF -= 1; talkN++; if ((talkN & 1) && pgm_read_byte(t + talkN - 1) != ' ') snd.tone(440 + (talkN & 6) * 40, 12); } }   // quack-quack typing
  int16_t x = 56, y = 6;
  for (uint8_t i = 0; i < talkN; i++) { char c = pgm_read_byte(t + i);
    if (c == '\n') { x = 56; y += 9; } else { at(x, y); pc(c); x = tx_; } }
  if (talkN >= len && (stT & 16)) { at(85, 52); pc('}'); }      // the B button blinks at the bottom centre of the bubble
  if (stT > 6 && ab.justPressed(B_BUTTON)) {
    if (talkN < len) talkN = len;
    else if (!talkPage) { talkPage = 1; talkN = 0; stT = 0; }
    else { score = 0; newDrop(); }
  }
}
void aim() {
  bool btn = ab.justPressed(B_BUTTON);
  if (dieMode < 4) {                                            // the dice screen: press to roll, press again to stop
    if (btn && stT > 10 && dieMode < 2) { dieMode++; dieT = 0; rs ^= micros() | 1; }   // (the exact moment you press stirs the luck)
    dieT++;
    bool flip = (dieMode == 1 && (dieT % 3) == 0) || (dieMode == 2 && dieT % (2 + dieT / 5) == 0);
    if (flip) { uint8_t g; do g = 1 + rnd() % 6; while (g == face); face = g; snd.tone(600 + face * 40, 6); }
    if (dieMode == 2 && dieT > 32) { dieMode = 3; dieT = 0; lane = face - 1; snd.tone(784, 60, 1047, 140); }
    if (dieMode == 3 && dieT > 70) { dieMode = 4; stT = 0; }
    int16_t b = 0; if (dieMode == 1 || dieMode == 2) { uint8_t t = (dieT * 3) % 24; b = (t < 12 ? t : 24 - t) / (dieMode == 1 ? 2 : 3); }
    FX::drawBitmap(44, 12 - b, FX_DIE, (dieMode == 1 || (dieMode == 2 && dieT < 26)) && (dieT & 2) ? 6 + (dieT >> 2) % 3 : face - 1, dbmMasked);   // tumbling, or showing a face
    if (dieMode == 3) { static const char T[] PROGMEM = "LANE"; at(4, 22); pp(T); bigNum(16, 32, lane + 1, 2); }
    else { static const char T[] PROGMEM = "ROLL FOR"; static const char U[] PROGMEM = "YOUR LANE"; at(10, 2); pp(T); at(64, 2); pp(U);
      at(48, 55); static const char P[] PROGMEM = "} ROLL"; static const char Q[] PROGMEM = "} STOP"; if (dieMode < 2) pp(dieMode ? Q : P); }
    return;
  }
  px += ((14 + lane * 20) - px) * 0.15f; follow(3);          // then the puck slides to its lane and drops
  drawBoard(); drawPuck(sx(px), sy(py));
  if (stT > 45) { px = 14 + lane * 20 + (int8_t)(rnd() % 9) - 4; vx = (frnd() - 0.5f) * 0.9f;   // a little different every drop
    st = S_FALL; stT = 0; snd.tone(880, 30, 660, 30, 440, 50); }
}
void fall() {
  bool slow = py > SLOT_Y - 34;                                 // the last moments: slow motion and a drum roll
  if (!slow || (tick & 1)) step();
  if (slow && (tick & 3) == 0) snd.tone(98 + (tick & 4) * 4, 25);
  shOff = shake ? ((tick & 2) ? 2 : -2) : 0; if (shake) shake--;
  for (uint8_t i = 0; i < N_SPINS; i++) { if (spinHit[i]) spinHit[i]--; spinA[i] += spinV[i]; spinV[i] *= 0.985f; if (spinV[i] > 0.3f) spinV[i] = 0.3f; if (spinV[i] < -0.3f) spinV[i] = -0.3f; }
  for (uint8_t i = 0; i < N_BUMPS; i++) if (bumpFlash[i]) bumpFlash[i]--;
  for (uint8_t i = 0; i < N_SLIDES; i++) if (slideHit[i]) slideHit[i]--;
  for (uint8_t i = 0; i < N_SEGS; i++) if (segFlash[i]) segFlash[i]--;
  for (uint8_t i = 0; i < N_TRIS; i++) if (triFlash[i]) triFlash[i]--;
  follow(5);
  drawBoard(); drawPuck(sx(px), sy(py));
  for (uint8_t i = 0; i < 10; i++) if (sparks[i].t) { Spark& k = sparks[i]; k.t--; k.x += k.vx; k.y += k.vy; if (tick & 1) k.vy++;
    ab.drawPixel((k.x >> 1) - camXI, (k.y >> 1) - camI + shOff, WHITE); }
  drawPops(); drawHud();
  if (py > SLOT_Y + 2) inSlot++; else inSlot = 0;
  if (py + R >= BH - 2 || inSlot > 90) {                      // landed in a slot
    slot = constrain((int16_t)(px - 1) / 14, 0, 8);
    slotPts = (uint32_t)pgm_read_word(SLOTV + slot) * mult;
    score += hitPts + slotPts + (wallHits == 0 ? 1000 : 0);
    st = S_RESULT; stT = 0;
    if (slot == 4) snd.tone(784, 100, 1047, 100, 1568, 300); else if (slotPts) snd.tone(659, 80, 880, 160); else snd.tone(233, 220, 175, 380);
  }
}
void result() {
#ifdef SCORETEST
  slotPts = 400000;
#endif                                               // the landing: the slot's prize, big
  drawBoard(); drawPuck(sx(px), sy(py));
  ab.fillRoundRect(24, 8, 80, 30, 4, BLACK); ab.drawRoundRect(24, 8, 80, 30, 4, WHITE);
  bigNum(64, 16, slotPts, 2);
  if (mult > 1) { at(92, 28); pc('X'); pn(mult); }
  if (stT > 100 || (stT > 30 && ab.justPressed(B_BUTTON))) {
    st = S_FINAL; stT = 0; newBest = score > best; if (newBest) { best = score; FX::saveGameState(best);   // saved in this game's own block on the FX chip
      snd.tone(523, 100, 659, 100, 784, 250); }                                   // (and a fanfare for a new best)
  }
}
void finalScreen() {
#ifdef SCORETEST
  score = 987654; best = 987654;
#endif                                          // the score, with where it came from
  FX::drawBitmap(2, 2, FX_DUCK, 0, dbmMasked);
  { static const char W0[] PROGMEM = "OUCH!"; static const char W1[] PROGMEM = "QUACK!"; static const char W2[] PROGMEM = "NICE!"; static const char W3[] PROGMEM = "LUCKY!";
    PGM_P w = score < 5000 ? W0 : score < 15000 ? W1 : score < 30000 ? W2 : W3; uint8_t n = plen(w);
    ab.fillRoundRect(2, 51, n * 6 + 5, 11, 3, BLACK); ab.drawRoundRect(2, 51, n * 6 + 5, 11, 3, WHITE); at(5, 53); pp(w); tc_ = WHITE; }
  { static const char T[] PROGMEM = "SCORE"; at(72, 4); pp(T); }
  bigNum(87, 18, score, score > 999999 ? 1 : 2);   // big up to 999,999
  if (newBest) { static const char T[] PROGMEM = "NEW BEST!"; at(60, 40); pp(T); }
  else { static const char T[] PROGMEM = "BEST "; at(54, 40); pp(T); pn(best); }
  { static const char T[] PROGMEM = "[MENU AGAIN]"; at(52, 55); pp(T); }   // clear of Puck
  if (stT > 40) {
    if (ab.justPressed(RIGHT_BUTTON) || ab.justPressed(B_BUTTON)) { score = 0; newDrop(); }
    if (ab.justPressed(LEFT_BUTTON)) { st = S_TITLE; tick = 0; }
  }
}

void setup() {
  ab.boot(); ab.display(); FX::begin(FX_DATA_PAGE, FX_SAVE_PAGE); FX::readDataBytes(FX_SEGS, (uint8_t*)SEGS, sizeof(SEGS)); FX::readDataBytes(FX_DOTS, (uint8_t*)DOTS, sizeof(DOTS)); FX::readDataBytes(FX_BUMPS, (uint8_t*)BUMPS, sizeof(BUMPS)); ab.flashlight(); ab.systemButtons(); ab.audio.begin(); ab.setFrameRate(60); ab.waitNoButtons();
  FX::loadGameState(best);                                    // (stays 0 if nothing was saved yet)
}
void loop() {
  if (!ab.nextFrame()) return;
  ab.pollButtons(); ab.clear(); tick++; stT++;
  switch (st) {
    case S_TITLE: title(); break;
    case S_AIM: aim(); break;
    case S_FALL: fall(); break;
    case S_RESULT: result(); break;
    case S_FINAL: finalScreen(); break;
    case S_SOUND: soundScreen(); break;
    case S_TALK: talkScreen(); break;
  }
  FX::display();
}
