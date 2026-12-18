// SIZE MATTERS, for the Arduboy FX. By jaychugstein. MIT License.
//
// How good is your eye? Every thing on screen is an exact number of lit pixels, and the game knows them all. The one with
// the most lit pixels is the biggest (dark details drawn on a thing don't count). Stretch the giraffe explains, then four modes:
//   WHICH IS BIGGER  two things: pick the bigger one (left / right, then B). How many in a row?
//   CUT IT IN HALF   10 cuts: slide the line (arrows), B where it splits the thing into two equal halves. Points for accuracy
//   TWINS            three things, two exactly the same size: pick both (B on each, A to un-pick). 3 lives: how many pairs?
//   TEST             20 questions of all three kinds, closer every question, graded A+ to F at the end
// No clock: take your time, but a quick answer earns a speed bonus (in the test and the cuts). Each mode keeps its best.
//
// The things are drawn by art/objects*.py and made at exact sizes by art/make_art.py; they live on the FX chip (fxdata.h),
// with the title and Stretch. B (the outer button) is the main button.

#include <Arduboy2.h>
#include <ArduboyTones.h>
#include <ArduboyFX.h>
#include "fxdata.h"
#include "font.h"

Arduboy2Base ab;
ArduboyTones snd(ab.audio.enabled);

enum { TITLE, INTRO, MENU, PLAY, REVEAL, OVER };
enum { BIGGER, HALF, TWINS };                              // the kinds of question
enum { M_TEST, M_BIGGER, M_CUT, M_TWINS };                 // the modes
uint8_t state = TITLE;
uint16_t tick;
uint8_t page, typed;                                       // (the intro: which page Stretch is on, how much of it is out)

// ---------------------------------------------------------------- text
uint8_t glyphW(char c, bool big) {
  if (c < 32 || c > 95) return 0;
  return pgm_read_byte((big ? BIGF : TINYF) + (c - 32) * 6);
}
uint8_t textW(const char* s, bool big, uint8_t sz = 1) {   // (s in RAM)
  uint8_t w = 0; while (*s) { uint8_t g = glyphW(*s++, big); if (g) w += (g + 1) * sz; } return w ? w - sz : 0;
}
void text(int16_t x, int8_t y, const char* s, bool big, uint8_t sz = 1, uint8_t col = WHITE) {
  const uint8_t* F = big ? BIGF : TINYF; uint8_t h = big ? 7 : 5;
  for (; *s; s++) {
    if (*s < 32 || *s > 95) continue;
    const uint8_t* g = F + (*s - 32) * 6; uint8_t w = pgm_read_byte(g);
    for (uint8_t cx = 0; cx < w; cx++) {
      uint8_t bits = pgm_read_byte(g + 1 + cx);
      for (uint8_t cy = 0; cy < h; cy++) if (bits >> cy & 1) {
        if (sz == 1) ab.drawPixel(x + cx, y + cy, col); else ab.fillRect(x + cx * sz, y + cy * sz, sz, sz, col);
      }
    }
    if (w) x += (w + 1) * sz;
  }
}
char tb[24];                                               // text made up on the fly
const char* P(const char* s) { strcpy_P(tb, s); return tb; }
void textC(int16_t cx, int8_t y, const char* s, bool big, uint8_t sz = 1) { text(cx - textW(s, big, sz) / 2, y, s, big, sz); }
const char* num(uint32_t n) { ultoa(n, tb, 10); return tb; }
// the end screen's score: the big font a bit under twice the size (each column and row doubled, but the middle column and
// rows 1 and 5 kept single: 9 x 12 for a digit)
uint8_t scoreW(const char* s) { uint8_t w = 0; for (; *s; s++) { uint8_t g = glyphW(*s, true); if (g) w += g * 2 - (g & 1) + 2; } return w ? w - 2 : 0; }
void scoreText(int16_t x, int8_t y, const char* s) {
  for (; *s; s++) {
    uint8_t w = glyphW(*s, true); if (!w) continue;
    const uint8_t* g = BIGF + (*s - 32) * 6;
    for (uint8_t cx = 0; cx < w; cx++) {
      uint8_t cw = (w & 1) && cx == w / 2 ? 1 : 2, bits = pgm_read_byte(g + 1 + cx), yy = y;
      for (uint8_t cy = 0; cy < 7; cy++) {
        uint8_t ch = cy == 1 || cy == 5 ? 1 : 2;
        if (bits >> cy & 1) ab.fillRect(x, yy, cw, ch, WHITE);
        yy += ch;
      }
      x += cw;
    }
    x += 2;
  }
}
// a button drawn round, like the real one: a white disc with its letter in black
void button(int16_t x, int8_t y, char c) {
  ab.fillRoundRect(x, y, 7, 7, 3, WHITE); char t[2] = { c, 0 }; text(x + 2, y + 1, t, false, 1, BLACK);
}

// ---------------------------------------------------------------- sounds
// Size Matters' own sounds, built on a tape measure: the clicks of its lock, the tick of its marks, the zip of the tape
// going back in, and tunes on the whole-tone scale (D E F# G# A# C), which none of the other games use.
const uint16_t S_MOVE[] PROGMEM = { 2794, 4, 0, 14, 2349, 4, TONES_END };                       // a ratchet tick-tick
const uint16_t S_PICK[] PROGMEM = { 1175, 12, 0, 12, 1760, 28, TONES_END };                     // the lock button: click-clack
const uint16_t S_RIGHT[] PROGMEM = { 1175, 55, 1319, 55, 1480, 55, 1865, 150, TONES_END };      // up the whole-tone scale
const uint16_t S_PERFECT[] PROGMEM = { 1175, 45, 1319, 45, 1480, 45, 1661, 45, 1865, 45, 2093, 45, 2349, 70, 2093, 70, 2349, 220, TONES_END };
const uint16_t S_WRONG[] PROGMEM = { 1661, 12, 1397, 12, 1175, 12, 988, 12, 831, 12, 698, 12, 0, 25, 117, 110, TONES_END };   // the tape zips back in: thunk
// three little tunes of its own: a good finish, a poor one (a shrug, not a sad trombone), and arriving at the menu
const uint16_t S_WIN[] PROGMEM = { 784, 90, 0, 30, 784, 90, 988, 120, 1175, 120, 1047, 90, 988, 90, 1175, 160, 0, 40, 1568, 380, TONES_END };
const uint16_t S_LOSE[] PROGMEM = { 784, 120, 659, 120, 523, 160, 0, 70, 587, 140, 440, 420, TONES_END };
const uint16_t S_MENU[] PROGMEM = { 880, 70, 1109, 70, 988, 70, 0, 30, 1319, 170, TONES_END };
const uint16_t S_TUNE[] PROGMEM = { 2349, 4, 0, 40, 2349, 4, 0, 40, 2349, 4, 0, 40, 2794, 4, 0, 60, 1480, 80, 1865, 200, TONES_END };   // the tape pulled out, then a ping
void tones(const uint16_t* t) { snd.tones(t); }

// ---------------------------------------------------------------- the game
uint8_t mode = 2;                                          // (M_CUT: the top of the menu)
uint32_t score, best[5];                                   // (each mode's best: the test and the cuts in points, bigger in a row, twins in pairs found;
                                                           //  and best[4], the test's best grade: its % plus 1, 0 before a test is done)
uint8_t round_, nRight;                                    // (which question; how many bigger/twins you got right in the test)
uint16_t basePts, maxPts, sumOff;                          // (grade points so far and the most there could be; cuts: total % off)
const uint8_t QUESTIONS = 20, CUTS = 10;                   // the test: 10 bigger, 5 twins, 5 cuts, in that pattern
bool newBest;

struct Shape { uint24_t a; uint8_t w, h, k, v; uint16_t n; };   // where it is on the FX chip, its size, which thing it is (and which turn), and its pixels
Shape sh[3];
uint8_t kind, cur, answer, odd, marked, bigK;              // (answer: the bigger one; odd: the one that isn't a twin; bigK: what's being cut)
uint8_t col[116], row[44];                                 // the big shape's pixels in each column and each row (cut it in half)
bool vert; uint8_t cut; uint16_t total;
uint16_t startT, tookT;
// the result
bool right; uint16_t gained, speedPts, off; uint8_t verdict; uint16_t leftN; uint8_t bestCut;
uint8_t revealT;

const uint8_t BX2[] = { 4, 68 }, BX3[] = { 4, 46, 88 }, BY = 12, BH = 42;   // the boxes: two side by side, or three (twins)
uint8_t nBox() { return kind == TWINS ? 3 : 2; }
uint8_t boxX(uint8_t i) { return kind == TWINS ? BX3[i] : BX2[i]; }
uint8_t boxW() { return kind == TWINS ? 36 : 56; }

uint24_t where(uint24_t ix, uint16_t i) {                  // look up where a picture is: 3-byte offsets (FFFFFF: there isn't one)
  uint8_t b[3]; FX::readDataBytes(ix + i * 3UL, b, 3);
  return b[2] == 0xFF ? 0xFFFFFF : b[0] | (uint16_t)b[1] << 8 | (uint24_t)b[2] << 16;
}
bool load(Shape& s, uint24_t a) {                          // read a picture's header (its width and height)
  if (a == 0xFFFFFF) return false;
  uint8_t h[4]; FX::readDataBytes(a, h, 4); s.a = a; s.w = h[1]; s.h = h[3]; return true;
}
uint24_t smallAddr(uint8_t size, uint8_t k, uint8_t v) {   // thing k, tilt v, at 300 + 20 x size pixels
  uint24_t o = where(FX_SMALLIX, ((uint16_t)size * NSH + k) * NV + v); return o == 0xFFFFFF ? o : FX_SMALL + o;
}
uint8_t usedK[(NALL + 7) / 8], nUsed;                                   // which things have come up (so none comes up twice till they've all had a go)
bool used(uint8_t k) { return usedK[k >> 3] >> (k & 7) & 1; }
void use(uint8_t k) { if (!used(k)) { usedK[k >> 3] |= 1 << (k & 7); if (++nUsed > NSH - 6) { memset(usedK, 0, sizeof usedK); nUsed = 0; } } }
// a thing of exactly 300 + 20 x size pixels, no wider than maxW, not thing notK (255: any)
// pick a thing: a drawn one, or (pat) one of the patterns (mazes, static...); onlyK: that thing and no other; notV: not that turn
bool pickSmall(Shape& s, uint8_t size, uint8_t maxW, uint8_t notK, uint8_t* kOut = nullptr, bool pat = false, uint8_t onlyK = 255, uint8_t notV = 255) {
  for (uint8_t tries = 0; tries < 60; tries++) {
    uint8_t k = onlyK != 255 ? onlyK : pat ? PAT0 + random(NSH - PAT0) : random(PAT0), v = random(NV);
    if (v == notV || k == notK || (onlyK == 255 && !pat && used(k) && tries < 50)) continue;   // (something new every time, unless that's not possible)
    if (load(s, smallAddr(size, k, v)) && s.w <= maxW) { s.n = 300 + size * 20; s.k = k; s.v = v; if (kOut) *kOut = k; return true; }
  }
  return false;
}
bool patRound() {                                          // now and then (1 round in 8, never two running), a round of patterns
  static bool last; last = !last && random(8) == 0; return last;
}
uint8_t closeness() { return round_ < 17 ? 20 - round_ : 3; }   // how far apart the sizes are, in % (20% at first, then down to 3%)
int8_t sizeApart(uint8_t size, bool up) {                 // the size that's closeness()% bigger (or smaller), at least 1 step away
  uint16_t n = 300 + size * 20, d = (uint32_t)n * closeness() / 100;
  int16_t m = up ? n + d : n - d; int16_t k = (m - 290) / 20;
  if (k == size) k += up ? 1 : -1;
  if (k < 0 || k > 20) return sizeApart(size, !up);    // (no room that way: go the other way)
  return k;
}

void newRound() {
  cur = 0; marked = 0; revealT = 0;
  kind = mode == M_BIGGER ? BIGGER : mode == M_CUT ? HALF : mode == M_TWINS ? TWINS : round_ % 4 == 3 ? HALF : round_ % 4 == 1 ? TWINS : BIGGER;
  if (kind == HALF) {
    uint8_t h[4]; Shape& s = sh[0];
    uint16_t i; for (uint8_t t = 0; t < 60; t++) { i = random(NBIG); bigK = pgm_read_byte(BIGK + i); if (!used(bigK)) break; }
    use(bigK);
    s.a = FX_BIG + where(FX_BIGIX, i); FX::readDataBytes(s.a, h, 4); s.w = h[1]; s.h = h[3];
    uint8_t way = pgm_read_byte(BIGWAY + i); vert = way ? way == 1 : random(2);   // (the way it can be cut exactly in half)
    memset(col, 0, sizeof col); memset(row, 0, sizeof row); total = 0;
    FX::seekData(s.a + 4);
    for (uint8_t p = 0; p < (s.h + 7) / 8; p++)
      for (uint8_t x = 0; x < s.w; x++) {
        uint8_t b = FX::readPendingUInt8();
        for (uint8_t k = 0; k < 8; k++) if (b >> k & 1) { col[x]++; row[p * 8 + k]++; total++; }
      }
    FX::readEnd();
    uint8_t len = vert ? s.w : s.h; cut = random(len / 4, len - len / 4);   // (start the line somewhere in the middle half)
  }
  else if (kind == TWINS) {
    bool pat = patRound();
    for (;;) {
      uint8_t size = random(0, 17), k0;                     // (300 to 620 pixels, so three fit across)
      odd = random(3); uint8_t a = odd == 0 ? 1 : 0, b = odd == 2 ? 1 : 2;
      if (pat) {                                           // patterns: the twins are one pattern twice, one of them turned; the odd one
        if (!pickSmall(sh[a], size, 32, 255, &k0, true)) continue;   // the same kind of pattern at another size
        if (!pickSmall(sh[b], size, 32, 255, nullptr, true, k0, sh[a].v)) continue;
        if (!pickSmall(sh[odd], sizeApart(size, random(2)), 32, 255, nullptr, true, k0)) continue;
        break;
      }
      if (!pickSmall(sh[a], size, 32, 255, &k0)) continue;
      if (!pickSmall(sh[b], size, 32, k0)) continue;
      if (!pickSmall(sh[odd], sizeApart(size, random(2)), 32, 255)) continue;
      if (sh[odd].k == sh[a].k || sh[odd].k == sh[b].k) continue;
      break;
    }
    for (uint8_t i = 0; i < 3; i++) use(sh[i].k);
  }
  else {
    bool pat = patRound();                                 // (a pattern round: two of the same kind of pattern, made differently)
    for (;;) {
      uint8_t size = random(min(round_ / 2, 8), 20), k0;    // (300 to 680 pixels; bigger as it gets closer, so the steps stay small)
      if (!pickSmall(sh[0], size, 56, 255, &k0, pat)) continue;
      if (!pickSmall(sh[1], sizeApart(size, random(2)), 56, pat ? 255 : k0, nullptr, pat, pat ? k0 : 255)) continue;   // (otherwise two different things)
      break;
    }
    use(sh[0].k); use(sh[1].k);
    if (random(2)) { Shape t = sh[0]; sh[0] = sh[1]; sh[1] = t; }
    answer = sh[1].n > sh[0].n;
  }
  startT = tick; state = PLAY;
}

uint8_t lives;                                             // (twins: 3 lives, one lost for each wrong pick)
void startGame() {
  lives = 3; score = 0; round_ = 0; nRight = 0; basePts = maxPts = sumOff = 0; newBest = false;
  newRound();
}

// ---------------------------------------------------------------- answering
bool streakMode() { return mode == M_BIGGER || mode == M_TWINS; }
uint16_t speedBonus() { uint16_t s = tookT / 60; return s < 3 ? 100 : s < 5 ? 50 : s < 8 ? 20 : 0; }   // (seconds taken)
uint8_t pct() {                                            // the left (or top) side's share, in whole %, rounded (49.5 and up is 50)
  return ((uint32_t)leftN * 200 + total) / (2 * total);
}
uint16_t leftOf(uint8_t c) {                               // the big shape's pixels before the line (the line's own row/column split evenly)
  uint16_t n = 0; for (uint8_t i = 0; i < c; i++) n += vert ? col[i] : row[i]; return n + (vert ? col[c] : row[c]) / 2;
}
void finish() {
  tookT = tick - startT; speedPts = 0;
  uint16_t worth = 100 + min(round_, 20) * 10;
  if (kind == HALF) {
    uint8_t len = vert ? sh[0].w : sh[0].h; uint16_t bd = 65535;   // the best line there is (a line can't always split it exactly:
    for (uint8_t c = 0; c < len; c++) { uint16_t d = abs((int16_t)(leftOf(c) * 2 - total)); if (d < bd) { bd = d; bestCut = c; } }   // a column holds many pixels)
    leftN = leftOf(cut);
    int16_t o = abs((int32_t)leftN * 1000 / total - 500) - abs((int32_t)leftOf(bestCut) * 1000 / total - 500);
    off = o > 0 ? o : 0;                                   // how far off the best line you were, in tenths of a %
    // no right or wrong here: points for how close you got (PERFECT when it reads 50/50, which every picture can: 500; then 300, less 30 for every % off)
    if (pct() == 50) off = 0;                              // (a 50/50 is spot on, whatever the tenths say)
    verdict = !off ? 0 : off <= 20 ? 1 : off <= 50 ? 2 : off <= 100 ? 3 : 4;
    right = true; gained = verdict == 0 ? 500 : off < 100 ? 300 - off * 3 : 0; worth = 500; sumOff += off;
  }
  else if (kind == TWINS) { right = !(marked >> odd & 1); gained = worth += 50; }
  else { right = cur == answer; gained = worth; }
  if (!right || streakMode()) gained = 0;                 // (the streak modes count answers in a row, not points)
  else if (gained) { speedPts = speedBonus(); gained += speedPts; }
  score += streakMode() ? right : gained;
  if (mode == M_TWINS && !right) lives--;
  // the grade: every question is worth the same. Right = 100, wrong = 0; a cut gets 100 for a 50/50, less 1 for every
  // tenth of a % off after that (so 5% off = 50, 10% off or more = 0). Speed never counts towards it.
  basePts += kind == HALF ? (verdict == 0 ? 100 : off < 100 ? 100 - off : 0) : right ? 100 : 0; maxPts += 100;
  if (kind != HALF && right) nRight++;
  if (!right) tones(S_WRONG);
  else tones(kind == HALF && verdict == 0 ? S_PERFECT : (gained || streakMode()) ? S_RIGHT : S_PICK);
  revealT = 0; state = REVEAL;
}

// ---------------------------------------------------------------- drawing
void corners(int16_t x, int8_t y, uint8_t w, uint8_t h) {  // viewfinder corners round a box
  ab.drawFastHLine(x, y, 5); ab.drawFastVLine(x, y, 5); ab.drawFastHLine(x + w - 5, y, 5); ab.drawFastVLine(x + w - 1, y, 5);
  ab.drawFastHLine(x, y + h - 1, 5); ab.drawFastVLine(x, y + h - 5, 5); ab.drawFastHLine(x + w - 5, y + h - 1, 5); ab.drawFastVLine(x + w - 1, y + h - 5, 5);
}
const uint8_t HEART[] PROGMEM = { 0b01010, 0b11111, 0b11111, 0b01110, 0b00100 };
const uint8_t HEART_EDGE[] PROGMEM = { 0b01010, 0b10101, 0b10001, 0b01010, 0b00100 };
void hud() {                                               // the bottom line: how far in you are, and the score (or your best streak)
  if (mode == M_TWINS) {                                   // twins: pairs found, and the lives left (a heart each; an empty one for each lost)
    strcpy_P(tb, PSTR("FOUND ")); ultoa(score, tb + 6, 10);
    for (uint8_t i = 0; i < 3; i++) {
      uint8_t x = 52 + i * 8;
      for (uint8_t r = 0; r < 5; r++) for (uint8_t c = 0; c < 5; c++)
        if (pgm_read_byte(HEART + r) >> (4 - c) & 1 && (i < lives || pgm_read_byte(HEART_EDGE + r) >> (4 - c) & 1)) ab.drawPixel(x + c, 57 + r);
    }
  }
  else if (streakMode()) { strcpy_P(tb, PSTR("IN A ROW ")); ultoa(score, tb + 9, 10); }
  else { strcpy_P(tb, mode == M_TEST ? PSTR("QUESTION ") : PSTR("CUT ")); ultoa(round_ + 1, tb + strlen(tb), 10); strcat_P(tb, PSTR(" OF ")); ultoa(mode == M_TEST ? QUESTIONS : CUTS, tb + strlen(tb), 10); }
  text(2, 57, tb, false);
  if (streakMode()) { strcpy_P(tb, PSTR("BEST ")); ultoa(best[mode], tb + 5, 10); } else num(score);
  text(126 - textW(tb, false), 57, tb, false);
}
void question() {                                          // the question at the top
  if (kind == BIGGER) { textC(64, 2, P(PSTR("WHICH IS BIGGER?")), true); return; }
  if (kind == TWINS) { textC(64, 2, P(PSTR("FIND THE TWINS")), true); return; }
  char q[28]; strcpy_P(q, PSTR("CUT THE ")); strcat_P(q, (const char*)pgm_read_word(NAMES + bigK)); strcat_P(q, PSTR(" IN HALF"));
  if (textW(q, true) > 124) { strcpy_P(q, PSTR("HALVE THE ")); strcat_P(q, (const char*)pgm_read_word(NAMES + bigK)); }
  textC(64, 2, q, true);
}

void invLine(bool v, int16_t at, uint8_t k) {             // one pixel of a cut line (k along it), drawn inverted so it shows on and off the thing
  int16_t x = v ? at : 2 + k, y = v ? 10 + k : at;
  ab.drawPixel(x, y, ab.getPixel(x, y) ? BLACK : WHITE);
}
void drawShapes() {
  if (kind == HALF) {
    Shape& s = sh[0]; int16_t x0 = 64 - s.w / 2, y0 = 12 + (40 - s.h) / 2;
    FX::drawBitmap(x0, y0, s.a, 0, dbmNormal);
    if (state == REVEAL) {                                 // the right-hand (or lower) part shaded, and where the true half was, dashed
      for (uint8_t y = 0; y < s.h; y++) for (uint8_t x = 0; x < s.w; x++)
        if ((vert ? x > cut : y > cut) && ((x + y) & 1)) ab.drawPixel(x0 + x, y0 + y, BLACK);
      for (uint8_t k = 0; k < (vert ? 46 : 124); k++) if (k & 2) invLine(vert, (vert ? x0 : y0) + bestCut, k);
    }
    for (uint8_t k = 0; k < (vert ? 46 : 124); k++) invLine(vert, (vert ? x0 : y0) + cut, k);   // your line, right across
    return;
  }
  uint8_t bw = boxW();
  for (uint8_t i = 0; i < nBox(); i++) {
    uint8_t x = boxX(i); FX::drawBitmap(x + (bw - sh[i].w) / 2, BY + (BH - sh[i].h) / 2, sh[i].a, 0, dbmNormal);
    bool good = kind == TWINS ? i != odd : i == answer, picked = kind == TWINS ? (marked >> i & 1) : i == cur;
    if (state == REVEAL) {
      if (good) ab.drawRect(x - 2, BY - 2, bw + 4, BH + 4);                           // the right answer, framed
      else if (picked) corners(x - 2, BY - 2, bw + 4, BH + 4);                         // what you picked, if it wasn't
    }
    else {
      if (kind == TWINS && picked) ab.drawRect(x - 2, BY - 2, bw + 4, BH + 4);          // a twin you've picked
      if (i == cur) { if (kind == TWINS && picked) ab.drawRect(x - 1, BY - 1, bw + 2, BH + 2); else corners(x - 2, BY - 2, bw + 4, BH + 4); }
    }
  }
}

void play() {
  if (kind == HALF) {
    uint8_t len = vert ? sh[0].w : sh[0].h;
    static uint8_t held;
    bool lft = vert ? ab.pressed(LEFT_BUTTON) : ab.pressed(UP_BUTTON), rgt = vert ? ab.pressed(RIGHT_BUTTON) : ab.pressed(DOWN_BUTTON);
    if (lft || rgt) { if (held == 0 || (held > 14 && held % 3 == 0)) { if (lft && cut > 0) cut--; if (rgt && cut < len - 1) cut++; } if (held < 255) held++; } else held = 0;
    if (ab.justPressed(B_BUTTON)) { finish(); return; }
  }
  else {
    if (ab.justPressed(LEFT_BUTTON) && cur > 0) { cur--; tones(S_MOVE); }
    if (ab.justPressed(RIGHT_BUTTON) && cur < nBox() - 1) { cur++; tones(S_MOVE); }
    if (ab.justPressed(B_BUTTON)) {
      if (kind != TWINS) { finish(); return; }
      marked |= 1 << cur; tones(S_PICK);
      if (__builtin_popcount(marked) == 2) { finish(); return; }
      for (uint8_t j = 1; j < 3; j++) { uint8_t i = (cur + j) % 3; if (!(marked >> i & 1)) { cur = i; break; } }   // (on to one not picked)
    }
    if (ab.justPressed(A_BUTTON) && kind == TWINS) marked &= ~(1 << cur);
  }
  question();
  drawShapes(); hud();
}

const char V0[] PROGMEM = "PERFECT!"; const char V1[] PROGMEM = "GREAT!"; const char V2[] PROGMEM = "GOOD"; const char V3[] PROGMEM = "CLOSE";
const char V4[] PROGMEM = "WAY OFF"; const char* const VS[] PROGMEM = { V0, V1, V2, V3, V4 };
void reveal() {
  if (revealT < 255) revealT++;
  // the top line: how you did
  strcpy_P(tb, kind == HALF ? (const char*)pgm_read_word(VS + verdict) : right ? PSTR("CORRECT!") : PSTR("WRONG!"));
  if (gained) { strcat_P(tb, PSTR(" +")); ultoa(gained - speedPts, tb + strlen(tb), 10); }
  if (speedPts) {                                          // (and the speed bonus beside it, small)
    char f[10]; strcpy_P(f, PSTR("FAST +")); ultoa(speedPts, f + 6, 10); uint8_t fw = textW(f, false);
    text(126 - fw, 3, f, false); textC((124 - fw) / 2, 2, tb, true);
  }
  else textC(64, 2, tb, true);
  drawShapes();
  // the bottom line: the pixels counting up (or how the cut split it)
  uint8_t T = kind == HALF ? 130 : 40;                    // (how long the count takes: the cut's percentages tick up slowly, for suspense)
  uint8_t t = revealT < T ? revealT : T;
  if (kind == HALF) {
    uint8_t l = pct();
    strcpy_P(tb, vert ? PSTR("LEFT ") : PSTR("TOP ")); ultoa(l * t / T, tb + strlen(tb), 10); strcat_P(tb, PSTR("%  "));
    strcat_P(tb, vert ? PSTR("RIGHT ") : PSTR("BOTTOM ")); ultoa((100 - l) * t / T, tb + strlen(tb), 10); strcat_P(tb, PSTR("%"));
    textC(64, 57, tb, false);
  }
  else for (uint8_t i = 0; i < nBox(); i++) {
    strcpy(tb, num((uint32_t)sh[i].n * t / T)); if (kind != TWINS) strcat_P(tb, PSTR(" PX"));
    textC(boxX(i) + boxW() / 2, 57, tb, false);
  }
  if (t < T && (revealT & 3) == 0) {                     // ruler marks going by: short ticks, and a lower, longer one every fifth
    uint16_t up = (uint32_t)t * 600 / T;
    if ((revealT >> 2) % 5 == 0) snd.tone(1175 + up, 16); else snd.tone(2349 + up, 3);
  }
  bool last = mode == M_TEST ? round_ == QUESTIONS - 1 : mode == M_CUT ? round_ == CUTS - 1 : mode == M_TWINS ? !lives : !right;
  // once the numbers have counted up, B moves on (a little B in the corner says so)
  if (revealT > T) text(123, 57, P(PSTR("B")), false);
  if (revealT > T && ab.justPressed(B_BUTTON)) {
    if (last) {
      uint16_t a = sumOff / CUTS; uint8_t pc = maxPts ? (uint32_t)basePts * 100 / maxPts : 0;
      bool save = false;
      if (score > best[mode]) { best[mode] = score; newBest = save = true; }
      if (mode == M_TEST && pc + 1u > best[4]) { best[4] = pc + 1; save = true; }   // (the best grade, kept apart from the best points)
      if (save) FX::saveGameState(best);
      // a good finish (the happy tune): a new best, a C or better, under 3% off on average, or a Squinter's streak
      bool good = newBest || (mode == M_TEST ? pc >= 60 : mode == M_CUT ? a <= 30 : mode == M_TWINS ? score >= 13 : score >= 8);
      tones(good ? S_WIN : S_LOSE); state = OVER; revealT = 0;
    }
    else { if (round_ < 250) round_++; newRound(); }   // (a streak can run on: the question number just stops counting up)
  }
}

// the grades (13) and ranks (12), best first, and what it takes to reach each, mode by mode
const char G0[] PROGMEM = "A+"; const char G1[] PROGMEM = "A"; const char G2[] PROGMEM = "A-"; const char G3[] PROGMEM = "B+";
const char G4[] PROGMEM = "B"; const char G5[] PROGMEM = "B-"; const char G6[] PROGMEM = "C+"; const char G7[] PROGMEM = "C";
const char G8[] PROGMEM = "C-"; const char G9[] PROGMEM = "D+"; const char G10[] PROGMEM = "D"; const char G11[] PROGMEM = "D-"; const char G12[] PROGMEM = "F";
const char* const GS[] PROGMEM = { G0, G1, G2, G3, G4, G5, G6, G7, G8, G9, G10, G11, G12 };
const uint8_t GRADE_AT[] PROGMEM = { 95, 90, 85, 82, 78, 75, 70, 65, 60, 57, 53, 50 };   // (% of the test's points; under 50 is an F)
const char R0[] PROGMEM = "PIXEL PERFECT"; const char R1[] PROGMEM = "HUMAN RULER"; const char R2[] PROGMEM = "EAGLE EYE";
const char R3[] PROGMEM = "HAWK EYE"; const char R4[] PROGMEM = "SHARP EYE"; const char R5[] PROGMEM = "KEEN EYE";
const char R6[] PROGMEM = "SQUINTER"; const char R7[] PROGMEM = "SLIGHTLY BLURRY"; const char R8[] PROGMEM = "NEEDS GLASSES";
const char R9[] PROGMEM = "WRONG GLASSES"; const char R10[] PROGMEM = "MOLE VISION"; const char R11[] PROGMEM = "BLIND AS A BAT";
const char* const RS[] PROGMEM = { R0, R1, R2, R3, R4, R5, R6, R7, R8, R9, R10, R11 };
const uint8_t RANK_TEST[] PROGMEM = { 98, 93, 88, 83, 78, 72, 66, 60, 54, 45, 30 };      // (% of the test's points, at least)
const uint8_t RANK_CUT[] PROGMEM = { 2, 5, 8, 12, 17, 23, 30, 40, 55, 75, 110 };        // (average off, in tenths of a %, at most)
const uint8_t RANK_BIG[] PROGMEM = { 40, 30, 23, 18, 14, 11, 8, 6, 4, 2, 1 };           // (in a row, at least)
const uint8_t RANK_TWINS[] PROGMEM = { 60, 45, 35, 28, 22, 17, 13, 9, 6, 3, 1 };        // (pairs found, at least)
uint8_t rankOf(const uint8_t* at, uint8_t n, uint16_t v, bool atMost) {   // which step v reaches (n steps, then the last)
  uint8_t r = 0; while (r < n && (atMost ? v > pgm_read_byte(at + r) : v < pgm_read_byte(at + r))) r++; return r;
}
void over() {                                              // the end: the test's grade, the streak, or how close the cuts were
  if (revealT < 255) revealT++;
  textC(64, 2, P(mode == M_TEST ? PSTR("TEST COMPLETE") : mode == M_CUT ? PSTR("ALL CUT") : mode == M_TWINS ? PSTR("OUT OF LIVES") : PSTR("STREAK OVER")), true);
  ab.drawFastHLine(2, 10, 124);
  // spaced down the screen: the score, what it means, then the rank on its own white label (the test has one more line, so
  // its rows sit a little closer)
  bool t = mode == M_TEST; uint8_t y = 13, gap = t ? 2 : 4;
  num(score); scoreText(64 - scoreW(tb) / 2, y, tb); y += 12 + gap;
  uint8_t r;
  if (t) {
    uint8_t pc = (uint32_t)basePts * 100 / maxPts;        // (the questions get very close by the end: graded on that curve)
    strcpy_P(tb, PSTR("GRADE: ")); strcat_P(tb, (const char*)pgm_read_word(GS + rankOf(GRADE_AT, 12, pc, false))); textC(64, y, tb, true);
    r = rankOf(RANK_TEST, 11, pc, false);
  }
  else if (mode == M_CUT) {
    uint16_t a = sumOff / CUTS; r = rankOf(RANK_CUT, 11, a, true);   // (average, in tenths of a %)
    strcpy_P(tb, PSTR("AVERAGE OFF ")); ultoa(a / 10, tb + 12, 10); strcat_P(tb, PSTR(".")); ultoa(a % 10, tb + strlen(tb), 10); strcat_P(tb, PSTR("%"));
    textC(64, y, tb, true);
  }
  else {
    uint16_t v = score > 999 ? 999 : score;
    if (mode == M_TWINS) { r = rankOf(RANK_TWINS, 11, v, false); textC(64, y, P(PSTR("PAIRS FOUND")), true); }
    else { r = rankOf(RANK_BIG, 11, v, false); textC(64, y, P(PSTR("IN A ROW")), true); }
  }
  y += 7 + gap;
  P((const char*)pgm_read_word(RS + r)); uint8_t w = textW(tb, true) + 8;   // the rank: black letters on a white label
  ab.fillRoundRect(64 - w / 2, y, w, 9, 2, WHITE); text(64 - w / 2 + 4, y + 1, tb, true, 1, BLACK); y += 9 + gap;
  if (t) { strcpy(tb, num(nRight)); strcat_P(tb, PSTR(" OF 15 RIGHT")); textC(64, y, tb, false); }
  strcpy_P(tb, newBest ? PSTR("NEW BEST!") : PSTR("BEST ")); if (!newBest) ultoa(best[mode], tb + 5, 10); text(2, 56, tb, false);
  uint8_t x = 126 - (9 + textW(P(PSTR("MENU")), false) + 4 + 9 + textW(P(PSTR("AGAIN")), false));   // A (round) MENU, B (round) AGAIN
  button(x, 55, 'A'); x += 9; text(x, 56, P(PSTR("MENU")), false); x += textW(tb, false) + 4;
  button(x, 55, 'B'); x += 9; text(x, 56, P(PSTR("AGAIN")), false);
  if (revealT > 30 && ab.justPressed(B_BUTTON)) { tones(S_TUNE); startGame(); }   // (the same mode again)
  if (revealT > 30 && ab.justPressed(A_BUTTON)) { tones(S_MENU); state = MENU; }
}

const char M0[] PROGMEM = "TEST"; const char M1[] PROGMEM = "WHICH IS BIGGER"; const char M2[] PROGMEM = "CUT IT IN HALF"; const char M3[] PROGMEM = "TWINS";
const char D0[] PROGMEM = "20 QUESTIONS. GRADED A+ TO F"; const char D1[] PROGMEM = "GO FOR A STREAK!";
const char D2[] PROGMEM = "10 CUTS. HOW CLOSE CAN YOU GET?"; const char D3[] PROGMEM = "3 LIVES. FIND SAME-SIZE PAIRS";
const char* const MS[] PROGMEM = { M0, M1, M2, M3 }; const char* const DS[] PROGMEM = { D0, D1, D2, D3 };
const uint8_t ORDER[] PROGMEM = { M_CUT, M_BIGGER, M_TWINS, M_TEST };   // the menu, top to bottom
void menu() {                                              // pick a mode (each shows its best)
  textC(64, 2, P(PSTR("PICK A MODE")), true);
  ab.drawFastHLine(2, 11, 124);
  for (uint8_t cx = 16; cx < 128; cx += 96) {             // a little diamond on a line each side of the heading
    ab.drawFastHLine(cx - 10, 5, 7); ab.drawFastHLine(cx + 4, 5, 7);
    for (uint8_t d = 0; d < 3; d++) { ab.drawFastHLine(cx - d, 3 + d, d * 2 + 1); ab.drawFastHLine(cx - d, 7 - d, d * 2 + 1); }
  }
  for (uint8_t r = 0; r < 4; r++) {                       // (in the order of ORDER)
    uint8_t i = pgm_read_byte(ORDER + r), y = 16 + r * 10;
    if (i == mode) ab.fillTriangle(2, y + 1, 2, y + 5, 4, y + 3);
    text(7, y, P((const char*)pgm_read_word(MS + i)), true);
    if (i == M_TEST) { if (best[4]) { strcpy_P(tb, PSTR("GRADE: ")); strcat_P(tb, (const char*)pgm_read_word(GS + rankOf(GRADE_AT, 12, best[4] - 1, false))); text(124 - textW(tb, false), y + 1, tb, false); } }   // (the test shows its best grade)
    else if (best[i]) { num(best[i]); text(124 - textW(tb, false), y + 1, tb, false); }
  }
  textC(64, 57, P((const char*)pgm_read_word(DS + mode)), false);
  uint8_t at = 0; while (pgm_read_byte(ORDER + at) != mode) at++;   // (where the cursor is in the list)
  if (ab.justPressed(UP_BUTTON) && at > 0) { mode = pgm_read_byte(ORDER + at - 1); tones(S_MOVE); }
  if (ab.justPressed(DOWN_BUTTON) && at < 3) { mode = pgm_read_byte(ORDER + at + 1); tones(S_MOVE); }
  if (ab.justPressed(A_BUTTON)) state = TITLE;
  if (ab.justPressed(B_BUTTON)) { tones(S_TUNE); startGame(); }
}

void title() {                                             // the title (with its buttons, sound on or off, drawn in)
  FX::drawBitmap(0, 0, ab.audio.enabled() ? FX_TITLE : FX_TITLE_OFF, 0, dbmNormal);
  if (ab.justPressed(LEFT_BUTTON) || ab.justPressed(RIGHT_BUTTON)) { if (ab.audio.enabled()) ab.audio.off(); else { ab.audio.on(); tones(S_PICK); } ab.audio.saveOnOff(); }
  if (ab.justPressed(B_BUTTON)) { randomSeed(micros() ^ tick); tones(S_PICK); state = INTRO; page = 0; typed = 0; }
}

// ---------------------------------------------------------------- Stretch the giraffe explains the game
const char I1[] PROGMEM = "HEY! I'M\nSTRETCH!|\nI LOVE TO\nMEASURE\nTHINGS!";
const char I2[] PROGMEM = "EVERYTHING\nHERE IS MADE\nOF PIXELS.";
const char I3[] PROGMEM = "THE OBJECT\nWITH THE\nMOST LIT\nPIXELS IS\nTHE BIGGEST.";
const char I4[] PROGMEM = "NOT TALLER.\nNOT WIDER.\nMORE PIXELS.\nTRUST ME.";
const char I5[] PROGMEM = "NO CLOCK.\nBUT QUICK\nANSWERS GET\nA BONUS.";
const char I6[] PROGMEM = "PICK A MODE.\nLET'S SEE\nHOW GOOD\nYOUR EYE IS.";
const char* const IS[] PROGMEM = { I1, I2, I3, I4, I5, I6 };
const uint8_t PAGES = 6;

void intro() {
  const char* t = (const char*)pgm_read_word(IS + page); uint8_t len = strlen_P(t);
  bool talking = typed < len;
  static uint8_t acc, wait;                                // the words come out a letter at a time (9 every 25 frames: about 22 a
  if (wait) wait--;                                        // second), Stretch humming each one. A | in the words is a pause
  else if (talking && (acc += 9) >= 25) {
    acc -= 25; char c = pgm_read_byte(t + typed++);
    if (c == '|') wait = 40;                               // (two thirds of a second)
    else if (c > ' ' && c != '\n') snd.tone(196 + (c & 7) * 33, 14);
  }
  // the mouth goes with the words: open on a vowel, shut on the rest (and on spaces), shut when done. Now and then a blink.
  char last = typed ? pgm_read_byte(t + typed - 1) : ' ';
  bool open = typed < len && (last == 'A' || last == 'E' || last == 'I' || last == 'O' || last == 'U' || last == 'Y');
  uint8_t f = open ? 1 : (tick % 160) < 7 ? 2 : 0;
  FX::drawBitmap(0, 1, FX_GIRAFFE, f, dbmNormal);
  // the speech bubble, its tail pointing at Stretch's mouth
  uint8_t lines = 1; for (uint8_t i = 0; i < len; i++) if (pgm_read_byte(t + i) == '\n') lines++;
  ab.drawRoundRect(48, 2, 78, lines * 9 + 7, 3, WHITE);   // (as tall as the page's lines)
  ab.drawFastVLine(48, 14, 5, BLACK); ab.drawLine(48, 13, 43, 18, WHITE); ab.drawLine(43, 18, 48, 19, WHITE);   // (its tip level with the mouth)
  uint8_t x = 53, y = 7;
  for (uint8_t i = 0; i < typed; i++) {
    char c = pgm_read_byte(t + i);
    if (c == '|') continue;
    if (c == '\n') { x = 53; y += 9; continue; }
    char one[2] = { c, 0 }; text(x, y, one, true); x += textW(one, true) + 1;
  }
  text(126 - textW(P(page == PAGES - 1 ? PSTR("B PLAY") : PSTR("B NEXT")), false), 57, tb, false);
  text(52, 57, P(PSTR("A SKIP")), false);
  if (ab.justPressed(A_BUTTON)) { tones(S_MENU); state = MENU; return; }
  if (ab.justPressed(B_BUTTON)) {
    if (talking) { typed = len; wait = 0; }                // (B shows the rest at once...)
    else if (page < PAGES - 1) { page++; typed = 0; tones(S_MOVE); }   // (...then turns the page)
    else { tones(S_MENU); state = MENU; }
  }
}

void setup() {
  ab.begin(); ab.setFrameRate(60);
  FX::begin(FX_DATA_PAGE, FX_SAVE_PAGE);
  if (!FX::loadGameState(best)) memset(best, 0, sizeof best);
  for (uint8_t i = 0; i < 4; i++) if (best[i] > 999999) best[i] = 0;
  if (best[4] > 101) best[4] = 0;
}

void loop() {
  if (!ab.nextFrame()) return;
  ab.pollButtons(); tick++;
  ab.clear();
  switch (state) {
    case TITLE: title(); break;
    case INTRO: intro(); break;
    case MENU: menu(); break;
    case PLAY: play(); break;
    case REVEAL: reveal(); break;
    case OVER: over(); break;
  }
  FX::display();
}
