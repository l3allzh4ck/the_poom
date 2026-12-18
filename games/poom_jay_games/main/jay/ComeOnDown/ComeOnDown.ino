// COME ON DOWN - a feel-good chain of bonus games for Arduboy FX / FX-C. You can't lose: each game feeds the next.
//  1. SLOT MACHINE: three reels of 1, 2 or 3 dice. Stop each reel with A. What you land is your dice (all three match: +3).
//  2. DICE: each A throws a die across the table. Their total is your coins.
//  3. PLUNKO: drop your coins as pucks (Left / Right picks the lane, A drops one). They bump each other. Slots pay cash,
//     each gem slot puts a PRIZE on the grand wheel, and the ? slots on the edges win a MYSTERY BOX (one per game).
//  4. GRAND WHEEL: watch your prizes go on, then spin: cash, a prize, SPIN AGAIN, DOUBLE CASH or a MYSTERY BOX.
//  5. MYSTERY BOX: if you won one, pick one of three boxes.
//  6. DOUBLE OR NOTHING: call a coin flip to double your cash, or lose it (prizes are safe).
// Your cash plus what your prizes are worth is your score. A and B do the same thing everywhere.
// The font lives on the FX chip; the best score is saved there too.
#include <Arduboy2.h>
#include <ArduboyTones.h>
#include "fxdata.h"
Arduboy2Base ab;
ARDUBOY_NO_USB
ArduboyTones snd(ab.audio.enabled);
#define AB_JUST (ab.justPressed(A_BUTTON) || ab.justPressed(B_BUTTON))
#define AB_HELD (ab.pressed(A_BUTTON) || ab.pressed(B_BUTTON))

// ---------------------------------------------------------------- text (5x7 font from the FX chip). '@' draws the A button.
int16_t tx_, ty_; uint8_t tc_ = WHITE;
void at(int16_t x, int16_t y) { tx_ = x; ty_ = y; }
void glyph(char c, uint8_t* gl) { uint8_t g = (c >= 32 && c <= 90) ? c - 32 : 0; FX::readDataBytes(FX_FONT + g * 5, gl, 5); }
void btn() {                                                    // a plain round button (A and B both work), sitting on a little lip
  int16_t cx = tx_ + 5, cy = ty_ + 3;
  ab.fillCircle(cx, cy + 1, 5, WHITE); ab.fillCircle(cx, cy, 5, BLACK); ab.fillCircle(cx, cy, 5, WHITE); ab.fillCircle(cx, cy, 4, BLACK);   // a ring with a lip under it
  tx_ += 12;
}
void pc(char c) { if (c == '@') { btn(); return; } uint8_t gl[5]; glyph(c, gl); for (uint8_t i = 0; i < 6; i++, tx_++) { uint8_t b = i < 5 ? gl[i] : 0; for (uint8_t j = 0; j < 7; j++) if (b >> j & 1) ab.drawPixel(tx_, ty_ + j, tc_); } }
// a little line builder: add words, numbers and money, then print it left, right or centred
char sb[26]; uint8_t sn;
void sbc(char c) { if (sn < 25) sb[sn++] = c; }
void sbP(uint16_t s) { char c; FX::seekData(FX_TEXT + s); while ((c = FX::readPendingUInt8())) sbc(c == '|' ? ' ' : c); FX::readEnd(); }   // a line of text from the FX chip (the T_ names are in art/text.py)
void sbN(uint32_t v) { char b[10]; uint8_t n = 0; do { b[n++] = '0' + v % 10; v /= 10; } while (v); while (n) sbc(b[--n]); }
void sbM(uint32_t v) { sbc('$'); char b[14]; uint8_t n = 0, d = 0; do { if (d && d % 3 == 0) b[n++] = ','; b[n++] = '0' + v % 10; v /= 10; d++; } while (v); while (n) sbc(b[--n]); }
int16_t sbW() { int16_t w = 0; for (uint8_t i = 0; i < sn; i++) w += sb[i] == '@' ? 12 : 6; return w - 1; }
void sbOut(int16_t x, int16_t y) { at(x, y); for (uint8_t i = 0; i < sn; i++) pc(sb[i]); sn = 0; }
void sbCtr(int16_t cx, int16_t y) { sbOut(cx - sbW() / 2, y); }
void sbRight(int16_t rx, int16_t y) { sbOut(rx - sbW(), y); }
void pp(uint16_t s) { sbP(s); sbOut(tx_, ty_); }
void pn(uint32_t v) { sbN(v); sbOut(tx_, ty_); }
void ctr(int16_t y, uint16_t s) { sbP(s); sbCtr(64, y); }
void bigc(int16_t x, int16_t y, char c, uint8_t k) { uint8_t gl[5]; glyph(c, gl); for (uint8_t i = 0; i < 5; i++) for (uint8_t j = 0; j < 7; j++) if (gl[i] >> j & 1) ab.fillRect(x + i * k, y + j * k, k, k, tc_); }
void bigSb(int16_t cx, int16_t y, uint8_t k) { int16_t x = cx - (sn * 6 * k - k) / 2; for (uint8_t i = 0; i < sn; i++, x += 6 * k) bigc(x, y, sb[i], k); sn = 0; }
void bigStr(int16_t cx, int16_t y, uint16_t s, uint8_t k) { sbP(s); bigSb(cx, y, k); }
int8_t SIN(uint8_t a) { return sinf(a * 0.02454f) * 127; }   // sine with 256 steps round, -127..127
void box(int16_t x, int16_t y, int16_t w, int16_t h) { ab.fillRect(x, y, w, h, BLACK); ab.drawRect(x, y, w, h, WHITE); }
void gem(int16_t cx, int16_t y, uint8_t c) { for (uint8_t k = 0; k < 3; k++) ab.drawFastHLine(cx - k, y + k, 2 * k + 1, c); for (uint8_t k = 0; k < 3; k++) ab.drawFastHLine(cx - 2 + k, y + 3 + k, 5 - 2 * k, c); }

// a small die face, 9 pixels square
const uint8_t COIN5[5] PROGMEM = { 0x0E, 0x11, 0x15, 0x11, 0x0E };   // a little coin, 5x5: a rim with a dot in the middle
void coin5(int16_t x, int16_t y) { for (uint8_t i = 0; i < 5; i++) { uint8_t b = pgm_read_byte(COIN5 + i); for (uint8_t j = 0; j < 5; j++) ab.drawPixel(x - 2 + i, y - 2 + j, b >> j & 1); } }
void die(int16_t x, int16_t y, uint8_t v) {
  ab.fillRoundRect(x - 1, y - 1, 11, 11, 3, BLACK); ab.fillRoundRect(x, y, 9, 9, 2, WHITE);
  auto pip = [&](uint8_t px, uint8_t py) { ab.drawPixel(x + px, y + py, BLACK); };
  if (v & 1) pip(4, 4);
  if (v >= 2) { pip(2, 2); pip(6, 6); }
  if (v >= 4) { pip(6, 2); pip(2, 6); }
  if (v == 6) { pip(2, 4); pip(6, 4); }
}

// ---------------------------------------------------------------- the prizes (their names and pictures are on the FX chip; '|' splits a name onto two lines)
const uint16_t PV[16] PROGMEM = { 670, 140, 610, 180, 90, 60, 380, 95, 1900, 120, 30, 160, 35, 75, 110, 7500 };   // in hundreds of dollars
#define JACKPOT 15
#define W_SPIN 16
#define W_MYS 17
#define W_DBL 18
#define W_CASH 255
char nm[16];
char* pnm(uint8_t p) { FX::readDataBytes(FX_NAMES + p * 16, (uint8_t*)nm, 16); return nm; }   // a prize's name
void sbS(const char* s) { for (; *s; s++) sbc(*s == '|' ? ' ' : *s); }
uint32_t pval(uint8_t p) { return pgm_read_word(PV + p) * 100UL; }
void icon(uint8_t p, int16_t x, int16_t y) {                 // a prize's little picture, from the FX chip
  uint8_t b[16]; FX::readDataBytes(FX_ICONS + p * 16, b, 16);
  for (uint8_t i = 0; i < 16; i++) for (uint8_t j = 0; j < 8; j++) if (b[i] >> j & 1) ab.drawPixel(x + i, y + j, WHITE);
}
bool twoLines(const char* s) { for (; *s; s++) if (*s == '|') return true; return false; }

// ---------------------------------------------------------------- the run
enum { S_TITLE, S_SOUND, S_SLOT, S_DICE, S_PLINKO, S_WHEEL, S_MYSTERY, S_COIN, S_RESULT };
uint8_t st = S_TITLE; uint16_t tick, stT, idle;
uint8_t nDice, coins, bonus, mys, matched;                     // what each game hands to the next
uint32_t cash, total, best; bool newBest, partied;
uint8_t won[12], nWon;                                         // the prizes you've won
uint32_t rv, rt;                                               // the cash counter rolls up from rv to rt
uint8_t party, shake;                                          // confetti and a screen shake, for big wins
bool fresh;                                                    // the first frame of a new stage
void go(uint8_t s) { st = s; stT = 0; fresh = true; }
bool hint(uint8_t n) { return idle > n; }                      // prompts only show up if you've been waiting a while
void finish() {
  total = cash; for (uint8_t i = 0; i < nWon; i++) total += pval(won[i]);
  newBest = total > best; if (newBest) { best = total; FX::saveGameState(best); }
  partied = false; rv = rt = 0; go(S_RESULT);
}

// ---------------------------------------------------------------- 1. the slot machine
struct Die { int16_t p[2], v[2]; uint8_t f, a; } dice[12];   // position and speed (x, y) in 1/64 pixels, the face showing, and how far it's turned (256 = a full turn)   // the dice roll's dice (the slot machine borrows them for its coin shower)
const uint16_t FANFARE[] PROGMEM = { 523, 90, 659, 90, 784, 90, 1047, 180, 784, 90, 1047, 90, 1319, 90, 1568, 450, TONES_END };   // three of a kind!
const uint8_t STRIP[12] PROGMEM = { 1, 2, 3, 1, 2, 1, 3, 2, 1, 2, 3, 2 };   // what's on each reel, round and round
float reel[3], reelTo[3]; uint8_t reelSt[3];                   // position (in symbols); 0 waiting, 1 spinning, 2 slowing, 3 stopped
uint8_t reelSym(uint8_t r) { return pgm_read_byte(STRIP + ((int16_t)(reel[r] + 0.5f) % 12)); }
void slotStart() { for (uint8_t i = 0; i < 3; i++) { reel[i] = (tick * (i + 3)) % 12; reelSt[i] = 0; } nDice = 0; matched = 0; nWon = 0; cash = 0; mys = 0; bonus = 0; rv = rt = 0; }
void slotScreen() {
  bool done = reelSt[2] == 3;
  if (AB_JUST) {
    if (!reelSt[0]) { for (uint8_t i = 0; i < 3; i++) reelSt[i] = 1; stT = 0; snd.tone(300, 40, 600, 60); }   // pull the lever
    else if (done) { if (stT > (matched ? 170 : 30)) { cash += nDice * 1000UL; go(S_DICE); } }   // each die is worth $1,000
    else for (uint8_t i = 0; i < 3; i++) if (reelSt[i] == 1) { reelSt[i] = 2; reelTo[i] = (int16_t)reel[i] + 9; snd.tone(1320, 25); break; }   // stop the next reel: a beep, then it tumbles a while
  }
  for (uint8_t i = 0; i < 3; i++) {
    if (reelSt[i] == 1) reel[i] += 0.2f + i * 0.02f;
    else if (reelSt[i] == 2) { float d = reelTo[i] - reel[i]; reel[i] += d > 4 ? 0.2f : d * 0.05f + 0.004f;
      if (d < 0.01f) { reel[i] = reelTo[i]; reelSt[i] = 3; snd.tone(330, 30, 165, 70);   /* a clunk as it locks in */ if (i == 2) { nDice = reelSym(0) + reelSym(1) + reelSym(2); stT = 0; snd.tone(523, 80, 659, 80, 784, 160);
        if (reelSym(0) == reelSym(1) && reelSym(1) == reelSym(2)) { matched = 1; nDice += 3; party = 200; shake = 30; snd.tones(FANFARE);
          for (uint8_t k = 0; k < 12; k++) { Die& c = dice[k]; c.p[0] = 56 * 64; c.p[1] = 46 * 64; c.v[0] = random(-104, 105); c.v[1] = -104 - random(96); } } /* all three match: 3 bonus dice */ } } }
    if (reel[i] >= 12) { reel[i] -= 12; reelTo[i] -= 12; }
    static uint8_t lastSym[3]; uint8_t ps = (uint8_t)reel[i];   // the tumblers clack as each symbol goes by
    if ((reelSt[i] == 1 || reelSt[i] == 2) && ps != lastSym[i] && !snd.playing()) snd.tone(523 + i * 131, 12);
    lastSym[i] = ps;
  }
  // draw: a slot machine cabinet with a marquee, three reel windows, a coin tray, and a lever on the side
  ab.drawRoundRect(0, 0, 112, 52, 4, WHITE); ab.drawRoundRect(1, 1, 110, 50, 3, WHITE);
  ab.fillRect(5, 3, 102, 9, WHITE); tc_ = BLACK; sbP(matched && done ? T_MATCH_PLUS_3_DICE : T_DICE_O_MATIC); sbCtr(56, 4); tc_ = WHITE;   // the marquee
  for (uint8_t k = 0; k < 26; k++) if ((k + (tick >> 3)) % 3 == 0) ab.drawPixel(5 + k * 4, 13, WHITE);   // chasing lights
  for (uint8_t i = 0; i < 3; i++) {
    int16_t x0 = 7 + i * 33, w = 31;
    ab.drawRect(x0 - 2, 15, w + 4, 32, WHITE); ab.drawRect(x0 - 1, 16, w + 2, 30, BLACK);   // chrome frame
    float p = reel[i]; int16_t base = (int16_t)p; float fr = p - base;
    for (int8_t k = -1; k <= 2; k++) {                          // the symbols moving down through the window
      uint8_t n = pgm_read_byte(STRIP + ((base + k + 12) % 12)); int16_t y = 27 - (int16_t)((k - fr) * 15);
      if (y < 17 || y + 9 > 45) continue;
      int16_t dx = x0 + (w - (n * 10 - 1)) / 2;
      for (uint8_t j = 0; j < n; j++) die(dx + j * 10, y, (n + j * 2) % 6 + 1);
    }
    if (reelSt[i] == 3) ab.drawRect(x0, 25, w, 13, WHITE);    // what it landed on
  }
  ab.fillTriangle(1, 28, 1, 34, 4, 31, WHITE); ab.fillTriangle(110, 28, 110, 34, 107, 31, WHITE);   // the pay line
  ab.drawRoundRect(36, 47, 40, 3, 1, WHITE);                    // the coin tray
  static uint8_t pullT; if (reelSt[0] && !pullT && stT < 2) pullT = 1;
  if (pullT && pullT < 40) pullT++;
  int16_t ky = 6 + SIN(pullT * 3) / 5;   // the lever: pulled down, then springs back
  if (!reelSt[0]) pullT = 0;
  ab.fillRect(112, 30, 5, 9, WHITE);
  ab.drawLine(119, 34, 119, ky, WHITE); ab.drawLine(120, 34, 120, ky, WHITE); ab.fillCircle(120, ky, 3, WHITE);
  if (matched && done && stT < 200) {                          // three of a kind: a big TRIPLE! and coins spraying out of the tray
    if (stT > 25 && stT < 170) { box(15, 15, 92, 32); bigStr(61, 18, T_TRIPLE, 2); sbP(T_PLUS_3_BONUS_DICE); sbCtr(61, 36); }
    for (uint8_t k = 0; k < 12; k++) { Die& c = dice[k]; c.v[1] += 4; int16_t x = (c.p[0] += c.v[0]) >> 6, y = (c.p[1] += c.v[1]) >> 6;
      coin5(x, y); }
  }
  if (!reelSt[0]) { if (hint(60)) ctr(55, T_PRESS_A_TO_PULL); }
  else if (!done) { if (hint(90)) ctr(55, T_PRESS_A_TO_STOP); }
  else { sbN(nDice); sbP(T_DICE_PLUS); sbM(nDice * 1000UL); if (stT > (matched ? 170 : 30) && hint(60)) sbP(T_A); sbCtr(64, 55); }
}

// ---------------------------------------------------------------- 2. the dice roll
uint8_t diceDone, counted, nT;                                // nT: how many dice you've thrown so far
void bigDie(int16_t x, int16_t y, uint8_t v, uint8_t a) {    // a chunky 15x15 die, turned by a as it tumbles; when it lands square it sits raised off its edge like a cube
  a &= 63;
  if (!a) { ab.fillRect(x - 1, y - 1, 19, 19, BLACK); ab.drawRoundRect(x + 2, y + 2, 15, 15, 3, WHITE);
    ab.fillRoundRect(x - 1, y - 1, 17, 17, 3, BLACK); ab.fillRoundRect(x, y, 15, 15, 3, WHITE); }
  int8_t c = SIN(a + 64), s = SIN(a); int16_t cx = x + 7, cy = y + 7;
  auto pt = [&](int8_t u, int8_t w, int16_t& X, int16_t& Y) { X = cx + (u * c - w * s) / 127; Y = cy + (u * s + w * c) / 127; };
  if (a) for (uint8_t k = 0; k < 2; k++) { int8_t h = k ? 7 : 9; int16_t x0, y0, x1, y1, x2, y2, x3, y3;   // a turned square: a black border, then the white face
    pt(-h, -h, x0, y0); pt(h, -h, x1, y1); pt(h, h, x2, y2); pt(-h, h, x3, y3);
    ab.fillTriangle(x0, y0, x1, y1, x2, y2, k); ab.fillTriangle(x0, y0, x2, y2, x3, y3, k); }
  auto pip = [&](int8_t u, int8_t w) { int16_t X, Y; pt(u, w, X, Y); ab.fillRect(X - (v == 1), Y - (v == 1), 2 + (v == 1), 2 + (v == 1), BLACK); };   // round-ish dots, the 1 a bit bigger
  if (v & 1) pip(0, 0);
  if (v >= 2) { pip(-4, -4); pip(4, 4); }
  if (v >= 4) { pip(4, -4); pip(-4, 4); }
  if (v == 6) { pip(-4, 0); pip(4, 0); }
}
void diceStart() { diceDone = 0; counted = 0; coins = 0; nT = 0; }
const int16_t LO[2] PROGMEM = { 0, 10 * 64 }, HI[2] PROGMEM = { 110 * 64, 46 * 64 }, SZ[2] PROGMEM = { 18 * 64, 18 * 64 };   // the table's edges, and how far apart dice sit
void bump() {                                                  // dice are square: any two that overlap get pushed apart the shorter way, and trade speeds if they were closing in
  for (uint8_t i = 0; i < nT; i++) for (uint8_t j = i + 1; j < nT; j++) { Die& d = dice[i]; Die& e = dice[j]; int16_t dd[2], o[2];
    for (uint8_t k = 0; k < 2; k++) { dd[k] = e.p[k] - d.p[k]; o[k] = pgm_read_word(SZ + k) - abs(dd[k]); }
    if (o[0] <= 0 || o[1] <= 0) continue;
    uint8_t k = o[0] < o[1] ? 0 : 1; int16_t m = (o[k] + 1) / 2; if (dd[k] < 0) m = -m; d.p[k] -= m; e.p[k] += m;
    int16_t rv2 = e.v[k] - d.v[k]; if (rv2 && (dd[k] > 0) == (rv2 < 0)) { int16_t t = d.v[k]; d.v[k] = e.v[k] * 7 / 8; e.v[k] = t * 7 / 8; } }
  for (uint8_t i = 0; i < nT; i++) for (uint8_t k = 0; k < 2; k++) { int16_t& p = dice[i].p[k]; p = constrain(p, (int16_t)pgm_read_word(LO + k), (int16_t)pgm_read_word(HI + k)); }
}
void diceScreen() {
  if (!diceDone) {
    if (nT < nDice && AB_JUST) { Die& d = dice[nT++]; d.p[0] = 0; d.p[1] = (10 + random(37)) * 64;   // each press throws one die onto the table
      d.v[0] = 150 + random(90); d.v[1] = random(-90, 91); d.f = random(1, 7); d.a = random(256); stT = 0; snd.tone(1000 + nT * 60, 25); }
    bool moving = false;
    for (uint8_t i = 0; i < nT; i++) { Die& d = dice[i]; int16_t sp = 0;
      for (uint8_t k = 0; k < 2; k++) { int16_t& p = d.p[k]; int16_t& v = d.v[k]; p += v; v = v * 127 / 128;   // rolling, slowing down, bouncing off the edges
        int16_t lo = pgm_read_word(LO + k), hi = pgm_read_word(HI + k);
        if (p < lo) { p = lo; v = -v * 11 / 16; } if (p > hi) { p = hi; v = -v * 11 / 16; if (!k) snd.tone(180, 15); }
        sp += abs(v); }
      uint8_t r = d.a & 63;
      if (sp > 12) { uint8_t o = d.a; d.a += sp >> 4; if ((o ^ d.a) & 0xC0) d.f = random(1, 7); moving = true; }   // tumbling: every quarter turn, a new face comes up
      else if (r) { d.a += r < 32 ? -(r < 4 ? r : 4) : (64 - r < 4 ? 64 - r : 4); moving = true; }   // and it settles flat
    }
    for (uint8_t pass = 0; pass < (moving ? 2 : 30); pass++) bump();
    if (nT == nDice && !moving && stT > 20) { diceDone = 1; stT = 0; snd.tone(150, 40); }
    else if (moving && (tick & 7) == 0) snd.tone(120 + random(80), 6);
  } else if (counted < nDice && stT % 24 == 0) { coins += dice[counted].f; cash += dice[counted].f * 100; snd.tone(600 + coins * 20, 40); counted++; if (counted == nDice) snd.tone(784, 80, 1047, 160); }
  else if (counted == nDice && AB_JUST && stT > 30) go(S_PLINKO);
  for (uint8_t i = 0; i < nT; i++) { int16_t x = dice[i].p[0] >> 6, y = dice[i].p[1] >> 6; bigDie(x, y, dice[i].f, dice[i].a);
    if (diceDone && i == counted - 1 && counted) ab.drawRoundRect(x - 3, y - 3, 23, 23, 4, WHITE); }   // the die being counted
  if (diceDone && counted && stT % 24 < 20 && (counted < nDice || stT < 30)) { Die& d = dice[counted - 1]; int16_t x = d.p[0] >> 6, y = d.p[1] >> 6;   // and what it's worth
    sbc('+'); sbM(d.f * 100); int16_t w = sbW(), ty = y > 18 ? y - 12 : y + 22; ab.fillRect(x + 7 - w / 2 - 1, ty - 1, w + 2, 9, BLACK); sbOut(x + 7 - w / 2, ty); }
  at(0, 0); pp(nT < nDice ? T_ROLL : T_DICE); pn(nT < nDice ? nDice - nT : nDice);
  rt = cash; sbM(rv); sbRight(127, 0);                        // your cash so far (top right, rolling up), and the coins once they're being counted
  if (counted) { coin5(60, 3); at(65, 0); pn(coins); }
  if (!nT && hint(45)) { box(10, 23, 108, 17); ctr(28, T_PRESS_A_TO_ROLL); }   // only before the first throw
  if (counted == nDice && stT > 30) { box(20, 19, 88, 27); sbN(coins); sbP(T_COINS2); sbCtr(64, 23); sbc('+'); sbM(coins * 100); if (hint(60)) sbP(T_A); sbCtr(64, 33); }
}

// ---------------------------------------------------------------- 3. plinko: one board, many pucks, and they bump
#define NP 10
struct Puck { int16_t x, y, vx, vy; uint8_t on, stuck; } pk[NP];   // position and speed in 1/64 pixels
uint32_t cash0; uint8_t lane = 3, dropT, toDrop, airborne, combo, comboT, tips;   // tips: the labels are up (the first A press just clears them)
const uint8_t EDGE[10] PROGMEM = { 0, 15, 30, 45, 53, 75, 83, 98, 113, 128 };   // the slots at the bottom
const uint8_t SVAL[9] PROGMEM = { 9, 1, 2, 0, 5, 0, 2, 1, 9 };                 // thousands of dollars; 0 = gem (a prize), 9 = ? (a mystery box)
uint8_t slotFlash[9];
struct Pop { int16_t x; uint8_t t, k; } pops[4];               // "+$2,000" floating up from where a puck lands
void pop(int16_t x, uint8_t k) { static uint8_t n; for (auto& q : pops) if (abs(q.x - x) < 80) q.t = 0; Pop& p = pops[n++ & 3]; p.x = x; p.t = 40; p.k = k; }
int16_t laneX(uint8_t l) { return 15 + l * 14; }
void plinkoStart() { tips = 1; cash0 = cash; for (auto& p : pk) p.on = 0; for (auto& p : pops) p.t = 0; toDrop = coins; bonus = 0; mys = 0; dropT = 0; lane = 3; combo = comboT = 0; for (auto& f : slotFlash) f = 0; }
bool pegAt(uint8_t r, uint8_t c, int16_t& x, int16_t& y) { y = 15 + r * 7; x = (r & 1) ? 15 + c * 14 : 8 + c * 14; return x < 124; }
bool hit(Puck& p, int16_t cx, int16_t cy, int16_t R, uint8_t k) {   // push a puck out of a circle (a peg or another puck) and bounce it off; k is the bounce in halves
  int16_t dx = p.x - cx, dy = p.y - cy; if ((int32_t)dx * dx + (int32_t)dy * dy >= (int32_t)R * R) return false;
  uint16_t ax = abs(dx), ay = abs(dy), l = ax > ay ? ax + ay * 3 / 8 : ay + ax * 3 / 8;   // about how far apart
  if (!l) { dx = random(2) ? 64 : -64; dy = -13; l = 64; }
  dx = dx * 64 / (int16_t)l; dy = dy * 64 / (int16_t)l;      // which way to push, 64 long
  p.x = cx + dx * R / 64; p.y = cy + dy * R / 64; int16_t vn = (p.vx * dx + p.vy * dy) / 64;
  if (vn < 0) { p.vx -= k * vn * dx / 128; p.vy -= k * vn * dy / 128; }
  return true;
}
void landPuck(Puck& p) {
  uint8_t s = 0; int16_t px = p.x >> 6; while (s < 8 && px >= pgm_read_byte(EDGE + s + 1)) s++;
  uint8_t k = pgm_read_byte(SVAL + s); slotFlash[s] = 20; p.on = 0;
  if (comboT) { if (combo < 12) combo++; } else combo = 0; comboT = 45;   // landings close together climb in pitch
  if (k == 0) { if (bonus < 8) { bonus++; pop(px, 0); snd.tone(1047, 40, 1568, 90); return; } k = 5; }
  else if (k == 9) { if (!mys) { mys = 1; pop(px, 9); snd.tone(523, 40, 1047, 40, 2093, 90); return; } k = 5; }
  cash += k * 1000UL; pop(px, k); snd.tone(700 + combo * 90 + k * 40, 40);
}
void tag(int16_t y, uint16_t t, bool inv) {                  // a small label in the tiny 3x5 font, in a snug box with a little black space round it
  sbP(t); int16_t w = sn * 4 + 3, x = 64 - w / 2, n = sn; sn = 0;
  ab.fillRect(x - 2, y - 1, w + 4, 11, BLACK); ab.fillRect(x, y, w, 9, inv ? WHITE : BLACK); ab.drawRect(x, y, w, 9, WHITE);
  for (uint8_t i = 0; i < n; i++) { char c = sb[i]; if (c == ' ') continue; uint8_t g[3]; FX::readDataBytes(FX_SMALL + (c == '+' ? 26 : c - 'A') * 3, g, 3);
    for (uint8_t k = 0; k < 3; k++) for (uint8_t j = 0; j < 5; j++) if (g[k] >> j & 1) ab.drawPixel(x + 2 + i * 4 + k, y + 2 + j, !inv); }
}
void arrow(int16_t x, int16_t y) { ab.fillRect(x, y, 2, 48 - y, WHITE); ab.fillTriangle(x - 2, 46, x + 3, 46, x, 51, WHITE); }   // a thick arrow down into a slot
void plinkoScreen() {
  bool L = ab.justPressed(LEFT_BUTTON), R = ab.justPressed(RIGHT_BUTTON);
  if (dropT) dropT--;
  if (comboT) comboT--;
  if (!tips && toDrop && !dropT && AB_JUST) {                             // each press drops one coin
    for (auto& p : pk) if (!p.on) { p = { (int16_t)(laneX(lane) * 64 + random(-32, 33)), 13 * 64, 0, 19, 1, 0 }; toDrop--; dropT = 10; snd.tone(900, 10); break; }
  }
  if (tips) { if (AB_JUST || L || R) tips = 0; }               // the first press of anything just clears the labels
  else { if (L && lane) lane--; if (R && lane < 7) lane++; }
  airborne = 0;
  for (auto& p : pk) if (p.on) {
    airborne++;
    p.vy += 3; if (p.vy > 83) p.vy = 83; p.vx = constrain(p.vx, -77, 77);   // falling, in 1/64 pixels
    p.x += p.vx; p.y += p.vy;
    if (p.x < 3 * 64) { p.x = 3 * 64; p.vx = abs(p.vx) / 2; } if (p.x > 124 * 64) { p.x = 124 * 64; p.vx = -abs(p.vx) / 2; }
    if (p.y < 10 * 64) { p.y = 10 * 64; p.vy = abs(p.vy) / 2; }   /* a ceiling under the top line */
    for (uint8_t r = 0; r < 5; r++) { int16_t py = (15 + r * 7) * 64; if (abs(p.y - py) > 256) continue;   // the pegs
      for (uint8_t c = 0; c < 9; c++) { int16_t x, y; if (!pegAt(r, c, x, y)) continue; x *= 64;
        if (hit(p, x, y * 64, 224, 3)) { p.vx += random(-11, 12); if (abs(p.vx) < 10) p.vx += p.x >= x ? 16 : -16;
          if ((tick & 1) == 0) snd.tone(1400 + random(400), 4); } } }
    for (auto& b : pk) if (b.on && &b != &p && hit(p, b.x, b.y, 256, 2)) snd.tone(500, 6);   // pucks bump each other
    if (p.y > 50 * 64) for (uint8_t s = 1; s < 9; s++) { int16_t e = pgm_read_byte(EDGE + s) * 64; if (abs(p.x - e) < 141) { p.x = e + (p.x < e ? -141 : 141); p.vx = -p.vx * 2 / 5; } }   // slot walls
    if (p.y >= 59 * 64) landPuck(p);
    if (abs(p.vy) < 3 && abs(p.vx) < 3) { if (++p.stuck > 40) { p.vx = random(2) ? 51 : -51; p.vy = -38; p.stuck = 0; } } else p.stuck = 0;
  }
  rt = cash;
  static uint8_t endT; if (toDrop || airborne || rv < rt) endT = 0; else if (++endT > 120) go(S_WHEEL);   // all landed and counted up: show what plinko paid, then on to the wheel   // all landed: on to the wheel
  // draw
  coin5(2, 3); at(7, 0); pn(toDrop);   // one line along the top: coins left, prizes and mystery box so far, and cash (the dropper and pucks pass over it)
  if (bonus) { int16_t x = tx_ + 6; gem(x, 0, WHITE); at(x + 4, 0); pn(bonus); }
  if (mys) { at(tx_ + 4, 0); pc('?'); }
  sbM(rv); sbRight(127, 0);
  for (uint8_t r = 0; r < 5; r++) for (uint8_t c = 0; c < 9; c++) { int16_t x, y; if (pegAt(r, c, x, y)) { ab.drawFastHLine(x - 1, y, 3, WHITE); ab.drawFastVLine(x, y - 1, 3, WHITE); } }
  for (uint8_t s = 0; s < 9; s++) {
    int16_t x0 = pgm_read_byte(EDGE + s), x1 = pgm_read_byte(EDGE + s + 1), w = x1 - x0; uint8_t k = pgm_read_byte(SVAL + s);
    if (s) ab.drawFastVLine(x0, 50, 14, WHITE);
    bool fl = slotFlash[s]; if (fl) slotFlash[s]--;             // lit up for a moment when a puck lands
    if (fl) ab.fillRect(x0 + 1, 52, w - 1, 12, WHITE);
    tc_ = fl ? BLACK : WHITE;
    if (k == 0) gem(x0 + w / 2, 54, tc_);
    else if (k == 9 && !mys) { at(x0 + (w - 5) / 2, 55); pc('?'); }
    else { sbN(k == 9 ? 5 : k);   /* once you have your mystery box, the ? slots pay 5K instead */ sbc('K'); sbOut(x0 + (w - sbW()) / 2, 55); }
    tc_ = WHITE;
  }
  for (auto& p : pops) if (p.t) { p.t--; int16_t y = 26 + p.t / 2;   // the floating wins
    if (p.k == 0) sbP(T_PRIZE); else if (p.k == 9) sbP(T_MYSTERY); else { sbc('+'); sbM(p.k * 1000UL); }
    int16_t w = sbW(), x = constrain(p.x - w / 2, 1, 126 - w); ab.fillRect(x - 1, y - 1, w + 2, 9, BLACK); sbOut(x, y); }
  for (auto& p : pk) if (p.on) coin5(p.x >> 6, p.y >> 6);
  int16_t lx = laneX(lane);                                     // the dropper
  ab.drawFastHLine(lx - 3, 8, 7, WHITE); ab.drawFastHLine(lx - 2, 9, 5, WHITE); ab.drawPixel(lx, 10, WHITE);   /* under the top line, so it never covers the numbers */
  if (toDrop && !dropT) coin5(lx, 13);
  if (endT) { box(14, 24, 100, 15); sbP(T_PLINKO); sbM(cash - cash0); sbCtr(64, 28); }   // what plinko paid
  if (tips) {                                       // until your first A press: what the ? and gem slots do, with arrows down to them
    bool fl = (tick & 127) < 24;                                 // the labels flash white for a moment, every couple of seconds
    ab.fillRect(7, 13, 114, 2, WHITE); tag(10, T_ADD_MYSTERY_BOX, fl); arrow(7, 13); arrow(119, 13);
    tag(32, T_ADD_WHEEL_PRIZE, fl); arrow(48, 41); arrow(78, 41); }
}

// ---------------------------------------------------------------- 4. the grand wheel
#define WEDGES 16
uint16_t wval[WEDGES]; uint8_t wp[WEDGES], shown;             // wp: what's on each wedge (a prize, a bonus, or W_CASH)
float wa, wv, zoom; uint8_t wst, lastW, flap, res, chg;            // angle (in wedges), speed, zoom 0..1; 0 building, 1 zooming in, 2 ready, 3 spinning, 4 stopped
uint32_t resV;
const uint16_t PLAIN[5] PROGMEM = { 2000, 5000, 3000, 10000, 4000 };
uint8_t goldAt(uint8_t k) { return (k * 7 + 3) % WEDGES; }     // where the k-th prize goes
void rotText(int16_t lx, int16_t ly, int8_t ux, int8_t uy, uint8_t L, uint8_t l) {   // line l of L lines of the line builder, centred on (lx, ly), running along (ux, uy)/64
  int16_t w = sn * 6 - 1, a0 = -w / 2, b0 = l * 8 - (L * 8 - 1) / 2;
  int16_t X = lx * 64 + a0 * ux - b0 * uy + 32, Y = ly * 64 + a0 * uy + b0 * ux + 32;
  for (uint8_t n = 0; n < sn; n++) { uint8_t gl[5]; glyph(sb[n], gl);
    for (uint8_t i = 0; i < 6; i++, X += ux, Y += uy) if (i < 5) for (uint8_t j = 0; j < 7; j++) if (gl[i] >> j & 1) ab.drawPixel((X - j * uy) >> 6, (Y + j * ux) >> 6, tc_); }
  sn = 0;
}
void rname(const char* q, int16_t lx, int16_t ly, int8_t ux, int8_t uy) {   // a prize name, one or two lines, centred
  uint8_t L = twoLines(q) ? 2 : 1, l = 0; char c;
  for (;;) { while ((c = *q) && c != '|') { sbc(c); q++; } rotText(lx, ly, ux, uy, L, l++); if (!c) return; q++; }
}
void wheelStart() {
  for (uint8_t i = 0; i < WEDGES; i++) { wval[i] = pgm_read_word(PLAIN + i % 5); wp[i] = W_CASH; }
  wp[0] = W_SPIN; wp[5] = W_DBL; wp[11] = mys ? W_CASH : W_MYS;   // one mystery box is the most you can have
  uint8_t ord[15]; for (uint8_t i = 0; i < 15; i++) ord[i] = i;
  for (uint8_t i = 0; i < 15; i++) { uint8_t j = random(i, 15), t = ord[i]; ord[i] = ord[j]; ord[j] = t; }   // a random set of prizes
  for (uint8_t k = 0; k < bonus; k++) wp[goldAt(k)] = k == 7 ? JACKPOT : ord[k];   // fill all 8 and the last one is the DREAM HOUSE
  shown = 0; wa = random(WEDGES); wv = 0; zoom = 0; wst = bonus ? 0 : 1; flap = 0;
}
uint8_t underPointer() { return ((int16_t)floorf(wa + 0.5f) % WEDGES + WEDGES) % WEDGES; }
bool isGold(uint8_t i) { for (uint8_t k = 0; k < shown; k++) if (goldAt(k) == i) return true; return false; }
void wheelScreen() {
  if (wst == 0) { if (stT % 40 == 20) { shown++; snd.tone(1047 + shown * 80, 60, 1568 + shown * 80, 90); if (shown >= bonus) { wst = 1; stT = 0; } } }
  else if (wst == 1) { if (stT > 40) { zoom += 0.025f; if (zoom >= 1) { zoom = 1; wst = 2; stT = 0; } } }   // a moment to admire it, then zoom in
  else if (wst == 2) { if (AB_JUST) { chg = 1; }               // tap A for a normal spin, or hold it to wind the wheel back and let go for a big one
    if (chg) { if (AB_HELD) { if (chg < 120) chg++; wa -= 0.004f; if ((chg & 7) == 0) snd.tone(300 + chg * 10, 20); }
      else { wst = 3; wv = chg < 12 ? 0.1f + random(100) / 3300.0f : 0.1f + chg * 0.0005f;   /* kept slow enough that the spokes stay visible */ chg = 0; snd.tone(200, 40, 400, 40, 800, 80); } } }
  else if (wst == 3) { wa += wv; wv *= 0.996f; if (wv < 0.02f) wv -= 0.00008f;
    uint8_t w = underPointer(); if (w != lastW) { lastW = w; flap = 5; snd.tone((isGold(w) ? 900 : 500) + (uint16_t)(wv * 3000), 8); }
    if (wv <= 0.002f) { wa = floorf(wa + 0.5f); wst = 4; stT = 0; w = underPointer(); res = wp[w];
      if (res == W_CASH) { resV = wval[w]; cash += resV; shake = 12; party = 70; snd.tone(784, 120, 1047, 120, 2093, 240); }
      else if (res < 16) { if (nWon < 12) won[nWon++] = res; party = 160; shake = 30; snd.tone(784, 100, 1047, 100, 1568, 500); }
      else if (res == W_SPIN) snd.tone(1047, 60, 1319, 60, 1568, 200);
      else if (res == W_MYS) { mys = 1; wp[w] = W_CASH; snd.tone(523, 60, 1047, 60, 2093, 200); }
      else { cash *= 2; shake = 16; snd.tone(659, 80, 1319, 80, 2637, 240); } } }
  else if (wst == 4) { if (res == W_SPIN) { if (stT > 70) { wst = 2; stT = 0; } }   // spin again: the wheel's ready for another go
    else if (AB_JUST && stT > 40) go(mys ? S_MYSTERY : S_COIN); }
  if (flap) flap--;
  // the wheel: small and whole while the prizes go on, then huge, zoomed in on its left side with its hub at the right edge
  float z = zoom * zoom * (3 - 2 * zoom), R = 30 + 88 * z, cx = 32 + 94 * z, cy = 32, rot = -1.5708f * z;
  uint8_t win = wst == 4 ? underPointer() : 99;
  for (uint8_t i = 0; i < WEDGES; i++) {
    float t0 = (i - wa - 0.5f) * 0.3927f + rot, t1 = t0 + 0.3927f, tc = t0 + 0.19635f;
    float w = i - wa; w = (w - 16 * floorf(w / 16 + 0.5f)) * 0.3927f;   // how far round from the pointer (-pi..pi)
    if (z > 0.5f && fabs(w) > 1.0f) continue;
    float s0 = sinf(t0), c0 = cosf(t0), sc = sinf(tc), cc = cosf(tc);
    int16_t x0 = cx + R * s0, y0 = cy - R * c0, x1 = cx + R * sinf(t1), y1 = cy - R * cosf(t1);
    bool g = isGold(i) || i == win;                              // prizes are gold, and the winner lights up
    if (g) ab.fillTriangle(cx, cy, x0, y0, x1, y1, WHITE);
    ab.drawLine(cx, cy, x0, y0, WHITE);
    { int16_t xm = cx + R * sc, ym = cy - R * cc;                 // the rim, two pixels thick
      for (int8_t e = 0; e < 2; e++) { ab.drawLine(x0 - e, y0, xm - e, ym, WHITE); ab.drawLine(xm - e, ym, x1 - e, y1, WHITE); } }
    ab.fillCircle(cx + (R - 4) * s0, cy - (R - 4) * c0, 2, g ? BLACK : WHITE);   // a steady bulb on the rim at each peg
    if (z > 0.8f && fabs(w) < 0.35f) {                         // what's on the wedge, written along it and centred in it
      float r = R * 0.6f; int16_t lx = cx + r * sc, ly = cy - r * cc; int8_t ux = -sc * 64, uy = cc * 64; uint8_t p = wp[i];
      tc_ = g ? BLACK : WHITE;
      if (p == W_CASH) { sbM(wval[i]); rotText(lx, ly, ux, uy, 1, 0); }
      else rname(pnm(p), lx, ly, ux, uy);
      tc_ = WHITE; }
  }
  ab.fillCircle(cx, cy, 5, WHITE); ab.fillCircle(cx, cy, 2, BLACK);
  { float dx = sinf(rot), dy = -cosf(rot), fl = flap > 2 ? 2 : 0;   // the pointer: it stays put and flicks as each peg passes
    int16_t tx = cx + dx * (R - 3) + dy * -fl, ty = cy + dy * (R - 3) + dx * fl, bx = cx + dx * (R + 9), by = cy + dy * (R + 9);
    int16_t ax = bx - dy * 6, ay = by + dx * 6, cx2 = bx + dy * 6, cy2 = by - dx * 6;
    ab.fillTriangle(ax, ay, cx2, cy2, tx, ty, WHITE); ab.drawLine(ax, ay, tx, ty, BLACK); ab.drawLine(cx2, cy2, tx, ty, BLACK); }
  if (zoom == 0) {                                             // beside the small wheel: each prize, as it's added
    if (shown) { sbP(T_PRIZE2); sbN(shown); sbCtr(96, 2); rname(pnm(wp[goldAt(shown - 1)]), 96, 25, 64, 0);
      sbP(T_ADDED_TO); sbCtr(96, 43); sbP(T_THE_WHEEL); sbCtr(96, 52); } }
  else if (wst == 2) { if (chg > 11) { box(76, 47, 50, 17); ab.fillRect(79, 50, chg * 44 / 120, 11, WHITE); }   // the power meter
    else if (hint(60)) { box(30, 47, 98, 17); sbP(T_SPIN_A); sbOut(35, 52); } }
  else if (wst == 4) {
    bool two = res < 16 || res == W_DBL;
    if (two) box(4, 40, 120, 24); else box(4, 47, 120, 17);
    if (res == W_CASH) sbP(T_YOU_WIN), sbM(resV);
    else if (res == W_SPIN) sbP(T_SPIN_AGAIN);
    else if (res == W_MYS) sbP(T_MYSTERY_BOX);
    else if (res == W_DBL) { sbP(T_CASH_DOUBLED); sbCtr(64, 43); sbP(T_NOW); sbM(cash); }
    else { sbS(pnm(res)); sbc('!'); sbCtr(64, 43); sbP(res == JACKPOT ? T_JACKPOT : T_WORTH); sbM(pval(res)); }
    if (res != W_SPIN && stT > 40 && hint(90)) sbP(T_A);
    sbCtr(64, 52);
  }
}

// ---------------------------------------------------------------- 5. the mystery box: pick one of three
uint8_t sel, mph, mres; uint32_t mv;              // mph: 0 picking, 1 opening; mres: 0 cash, 1 double, 2 a prize
void mysStart() { sel = 1; mph = 0; }
void mysScreen() {
  if (mph == 0) {
    if (ab.justPressed(LEFT_BUTTON) && sel) { sel--; snd.tone(600, 15); }
    if (ab.justPressed(RIGHT_BUTTON) && sel < 2) { sel++; snd.tone(600, 15); }
    if (AB_JUST) { mph = 1; stT = 0; uint8_t r = random(12);
      if (r < 5) { mres = 0; mv = random(1, 6) * 5000UL; cash += mv; }
      else if (r < 7) { mres = 1; cash *= 2; }
      else { mres = 2; mv = random(15); if (nWon < 12) won[nWon++] = mv; } }
  } else {
    if (stT < 40) { if (stT % 5 == 0) snd.tone(300 + stT * 25, 25); }   // a drum roll as the lid comes up
    else if (stT == 40) { shake = mres == 2 ? 30 : 14; if (mres == 2) party = 160; snd.tone(784, 100, 1047, 100, 1568, 400); }
    else if (AB_JUST && stT > 70) go(S_COIN);
  }
  if (mph == 0) ctr(0, T_PICK_A_MYSTERY_BOX);
  for (uint8_t i = 0; i < 3; i++) {
    int16_t x = 9 + i * 40, y = 22; bool me = i == sel;
    if (mph == 0 && me) y -= 3;
    int16_t lift = (mph && me) ? (stT < 40 ? stT : 40) / 3 : 0, ly = y - 6 - lift;
    bool open = mph && me && stT >= 40;
    ab.fillRect(x, y, 30, 20, open ? WHITE : BLACK); ab.drawRect(x, y, 30, 20, WHITE);   // the box, wrapped in ribbon
    if (!open) { ab.drawFastVLine(x + 14, y, 20, WHITE); ab.drawFastVLine(x + 15, y, 20, WHITE); ab.drawFastHLine(x, y + 9, 30, WHITE);
      box(x + 10, y + 4, 10, 11); at(x + 13, y + 6); pc('?'); }
    else { tc_ = BLACK; at(x + 13, y + 7); pc(mres == 2 ? '*' : '$'); tc_ = WHITE; }
    ab.fillRect(x - 2, ly, 34, 6, WHITE); ab.fillRect(x + 14, ly, 2, 6, BLACK);   // the lid and its bow
    ab.fillCircle(x + 12, ly - 2, 2, WHITE); ab.fillCircle(x + 17, ly - 2, 2, WHITE);
    if (mph == 0 && me) ab.fillTriangle(x + 11, 49, x + 19, 49, x + 15, 45, WHITE);
  }
  if (mph == 0) { if (hint(60)) ctr(54, T_PICK_A_OPEN); }
  else if (stT >= 40) { box(4, 42, 120, 22);
    if (mres == 0) { ctr(44, T_CASH_PRIZE); sbM(mv); }
    else if (mres == 1) { ctr(44, T_DOUBLE_CASH); sbP(T_NOW); sbM(cash); }
    else { sbS(pnm(mv)); sbc('!'); sbCtr(64, 44); sbP(T_WORTH); sbM(pval(mv)); }
    if (stT > 70 && hint(90)) sbP(T_A);
    sbCtr(64, 52); }
}

// ---------------------------------------------------------------- 6. double or nothing: a coin flip for your cash (prizes are safe)
uint8_t cph, pick, flip;                                       // cph: 0 play?, 1 heads or tails?, 2 flipping, 3 landed; flip: 0 heads, 1 tails
void opt(int16_t x, uint16_t s, bool on) { sbP(s); int16_t w = sbW(); if (on) ab.fillRect(x - 2, 50, w + 4, 11, WHITE); tc_ = on ? BLACK : WHITE; sbOut(x, 52); tc_ = WHITE; }   // a choice: lit up when it's picked
void coin(int16_t cx, int16_t y, int16_t h, bool t) {          // a coin, h tall each way from its middle (it squashes flat as it flips end over end), with H or T on it
  int16_t cy = y + 14;
  ab.fillRoundRect(cx - 14, cy - h, 29, h * 2 + 1, h, WHITE);   // the rim
  if (h > 3) ab.fillRoundRect(cx - 12, cy - h + 2, 25, h * 2 - 3, h - 2, BLACK);   // a groove inside it
  if (h > 4) ab.fillRoundRect(cx - 11, cy - h + 3, 23, h * 2 - 5, h - 3, WHITE);   // and the face
  if (h > 9) { tc_ = BLACK; bigc(cx - 5, cy - 7, t ? 'T' : 'H', 2); tc_ = WHITE; ab.drawPixel(cx, cy - 9, BLACK); ab.drawPixel(cx, cy + 9, BLACK); }
}
void coinScreen() {
  if (cph < 2) {
    if (ab.justPressed(LEFT_BUTTON) || ab.justPressed(RIGHT_BUTTON)) { pick ^= 1; snd.tone(600, 15); }
    if (!cph) { bigStr(64, 3, T_DOUBLE, 2); ctr(21, T_OR_NOTHINGQ);   // two coins spinning on either side
      for (uint8_t k = 0; k < 2; k++) { uint8_t a = tick * 2 + k * 64; coin(k ? 113 : 14, 10, abs(SIN(a)) * 14 / 127, (uint8_t)(a + 64) >> 7); }
      opt(40, T_YES, !pick); opt(76, T_NO, pick); }
    else { ctr(1, T_HEADS_OR_TAILSQ);                    // heads and tails coins: the one you're on floats up and bobs
      for (uint8_t k = 0; k < 2; k++) { coin(k ? 88 : 40, pick == k ? 9 + SIN(tick * 4) / 50 : 14, 14, k); opt(k ? 74 : 26, k ? T_TAILS : T_HEADS, pick == k); } }
    if (AB_JUST) { if (!cph && pick) { finish(); return; } if (!cph) pick = 0; cph++; stT = 0; flip = random(2);   /* keep your heads or tails call for the flip */ snd.tone(800, 30, 1200, 40); }
    return; }
  int16_t w = 14, y = 12;                                      // the toss: up and back down, flipping end over end
  if (cph == 2) { w = abs(SIN(stT * 6)) * 14 / 127; y -= SIN(stT) / 7; if ((stT & 7) == 0) snd.tone(900 + (stT & 8) * 40, 10);
    sbP(T_YOU_CALLED); sbP(pick ? T_TAILS : T_HEADS); sbCtr(64, 55);
    if (stT >= 128) { cph = 3; stT = 0; w = 14; y = 12;
      if (flip == pick) { cash *= 2; party = 160; shake = 20; snd.tone(784, 100, 1047, 100, 1568, 400); } else { cash = 0; snd.tone(392, 150, 262, 300); } } }
  coin(64, y, w, cph == 3 ? flip : (stT >> 5) & 1);
  if (cph == 3) { box(4, 42, 120, 22); ctr(44, flip == pick ? T_DOUBLED : T_NOTHING);
    sbP(T_CASH); sbM(cash); if (stT > 60 && hint(60)) sbP(T_A); sbCtr(64, 53);
    if (AB_JUST && stT > 60) finish(); }
}

// ---------------------------------------------------------------- screens
void titleScreen() {                                           // the title is one picture, straight from the FX chip onto the screen
  FX::readDataBytes(FX_TITLE + (tick & 128) * 8, ab.getBuffer(), 1024);   // the bulbs swap every two seconds
  if (AB_JUST) { randomSeed(micros()); snd.tone(523, 60, 784, 60, 1047, 140); go(S_SOUND); }
}
void soundScreen() {
  for (uint8_t k = 0; k < 4; k++) {                            // balloons floating up on both sides
    int16_t x = (k < 2 ? 9 : 105) + (k & 1) * 14 + SIN(tick * 2 + k * 64) / 50, y = 74 - (tick / 2 + k * 37) % 92;
    ab.drawLine(x, y + 7, x + SIN(tick * 4 + k * 50) / 60, y + 18, WHITE);
    ab.fillCircle(x, y, 6, WHITE); ab.drawPixel(x, y + 7, WHITE); ab.drawPixel(x - 3, y - 2, BLACK); ab.drawPixel(x - 2, y - 3, BLACK); }
  bigStr(64, 6, T_SOUND, 2); bigStr(64, 35, ab.audio.enabled() ? T_ON : T_OFF, 2);
  ab.fillTriangle(64, 28, 60, 32, 68, 32, WHITE); ab.fillTriangle(60, 52, 68, 52, 64, 56, WHITE);
  if (ab.justPressed(UP_BUTTON) || ab.justPressed(DOWN_BUTTON)) { ab.audio.toggle(); ab.audio.saveOnOff(); snd.tone(523, 70, 659, 70, 1047, 160); }   // sound on: a little toot
  if (AB_JUST && stT > 5) { slotStart(); snd.tone(784, 60, 1047, 120); go(S_SLOT); }
}
void resultScreen() {                                           // the tally: each line lands with a ding, then the total rolls up
  uint8_t rows = 1 + (nWon < 3 ? nWon : 3); uint16_t endT = 25 * (rows + 1);
  if (ab.justPressed(LEFT_BUTTON)) { go(S_TITLE); return; }     // Left: back to the title
  if (ab.justPressed(A_BUTTON | B_BUTTON | RIGHT_BUTTON)) { if (rv < total) { stT = endT + 1; rv = rt = total; } else { slotStart(); go(S_SLOT); return; } }
  if (stT >= endT) rt = total;
  if (newBest && rv == total && !partied) { partied = true; party = 160; shake = 20; snd.tone(784, 100, 1047, 100, 1568, 500); }
  if (rv == total && hint(150)) ctr(1, T_BACK_AGAIN);          // Left: title, Right or A: again          // after a wait: how to go back or play again
  else if (newBest && rv == total) ctr(0, T_NEW_BEST_SCORE);
  else { at(0, 0); pp(T_PAYOUT); if (!newBest) { sbP(T_BEST); sbM(best); sbRight(127, 0); } }
  for (uint8_t r = 0; r < rows; r++) {
    uint16_t t = 25 * (r + 1); if (stT < t) break;
    if (stT == t) snd.tone(1200 + r * 200, 60);
    int16_t y = 11 + r * 9; uint32_t v;
    if (r == 0) { at(0, y); pp(T_CASH2); v = cash; }
    else { uint8_t p = won[r - 1]; char* q = pnm(p); char c; icon(p, 0, y - 1); while ((c = *q++) && c != '|') sbc(c); sbOut(19, y); v = pval(p); }   // its picture and name
    sbM(v); sbRight(127, y);
  }
  ab.drawFastHLine(0, 45, 128, WHITE);
  if (rt) { sbM(rv); bigSb(64, 48, 2); }
}

void confetti(uint8_t t) {                                     // confetti drifting down
  for (uint8_t i = 0; i < 18; i++) { int16_t y = (i * 23 + t * (2 + i % 3) / 2) % 72 - 8, x = (i * 53 + (i & 1 ? t : -t) / 5) & 127;
    ab.fillRect(x, y, 2, 2, BLACK); ab.drawPixel(x, y, WHITE); ab.drawPixel(x + 1, y + 1, WHITE); }
}
void setup() {
  ab.boot(); ab.display(); FX::begin(FX_DATA_PAGE, FX_SAVE_PAGE); ab.audio.begin(); ab.setFrameRate(60); ab.waitNoButtons();
  if (!FX::loadGameState(best)) best = 0;
}
void loop() {
  if (!ab.nextFrame()) return;
  ab.pollButtons(); ab.clear(); tick++;
  if (ab.buttonsState()) idle = 0; else if (idle < 999) idle++;
  if (rv > rt) rv = rt;                                        // the cash counter rolls up, ka-ching
  else if (rv < rt) { rv += (rt - rv) / 10 + 1; if ((tick & 3) == 0 && !snd.playing()) snd.tone(1800 + (tick & 12) * 50, 8); }
  stT++; bool f = fresh; fresh = false;
  if (party) { party--; confetti(160 - party); }                 // confetti falls behind the words and boxes
  if (st == S_SOUND || st == S_COIN) confetti(tick >> 1);                     // the title and sound screens always have confetti behind them
  switch (st) {
    case S_TITLE: titleScreen(); break;
    case S_SOUND: soundScreen(); break;
    case S_SLOT: slotScreen(); break;
    case S_DICE: if (f) diceStart(); diceScreen(); break;
    case S_PLINKO: if (f) plinkoStart(); plinkoScreen(); break;
    case S_WHEEL: if (f) wheelStart(); wheelScreen(); break;
    case S_MYSTERY: if (f) mysStart(); mysScreen(); break;
    case S_COIN: if (f) cph = pick = 0; coinScreen(); break;
    case S_RESULT: resultScreen(); break;
  }
  if (shake) { shake--; int8_t d = (shake & 4) ? 2 : -2; if (shake < 10) d /= 2;   // a quick side-to-side shake
    uint8_t* b = ab.getBuffer();
    for (uint8_t p = 0; p < 8; p++) { uint8_t* r = b + p * 128; if (d > 0) { memmove(r + d, r, 128 - d); memset(r, 0, d); } else { memmove(r, r - d, 128 + d); memset(r + 128 + d, 0, -d); } } }
  FX::display();
}
