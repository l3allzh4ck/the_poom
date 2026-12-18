// PAST FUTURE - a birthday reading for the Arduboy FX (by Jay Chugstein, Nov 2026)
// ME: a hooded figure behind a candle asks the day you were born, then reads your life back to you: the day of the week and
// its old rhyme, how many days you have lived and heartbeats and full moons, how rare your birthday is and what else falls
// on it, your star sign, your Chinese zodiac animal and element, your birthstone and flower, your life path number, your
// generation, and what happened the year you were born (1946 to 2026), ending on a card of it all.
// US: two birthdays, compared by star signs, Chinese zodiac, elements and life paths, each explained, then the score.
// Everything he says is on the FX chip, made by art/pages.py.
#include <Arduboy2.h>
#include <ArduboyTones.h>
#include "art.h"
#include "fxdata.h"

Arduboy2Base ab;
ArduboyTones snd(ab.audio.enabled);
const uint16_t FANFARE[] PROGMEM = { 523, 120, 659, 120, 784, 120, 1047, 450, TONES_END };   // a great or good match
const uint16_t TUNE[] PROGMEM = { 220, 300, 0, 60, 262, 300, 0, 60, 247, 300, 0, 60, 208, 700, TONES_END };   // the title: low and sad
const uint16_t SEE[] PROGMEM = { 440, 140, 311, 140, 220, 420, TONES_END };     // the third eye opens
uint16_t tick;

// ------------------------------------------------------------------------------------------------ lettering
// The Oracle's own letters (4x6, sharp, M N W a pixel wider), each a little up or down so they never sit quite straight.
uint8_t glyph(char c) { const char* p = strchr_P(FCHARS, c); return p ? p - FCHARS : sizeof(FCHARS) - 2; }   // (unknown: a space)
uint8_t cw(char c) { return pgm_read_byte(FONT + glyph(c) * 6); }
void ch(int16_t x, int16_t y, char c, uint8_t colour, uint8_t sz = 1) {
  const uint8_t* g = FONT + glyph(c) * 6; uint8_t w = pgm_read_byte(g);
  for (uint8_t i = 0; i < w; i++) { uint8_t b = pgm_read_byte(g + 1 + i);
    for (uint8_t r = 0; r < 6; r++) if (b >> r & 1) { if (sz == 1) ab.drawPixel(x + i, y + r, colour); else ab.fillRect(x + i * sz, y + r * sz, sz, sz, colour); } }
}
uint8_t textW(const char* s) { uint8_t w = 0; while (*s && *s != '\n') w += cw(*s++) + 1; return w ? w - 1 : 0; }   // (s in RAM, one line)
uint8_t font;                                               // the page's look: font 0 small, 1 medium, 2 bold
uint8_t bglyph(char c) { const char* p = strchr_P(BFCH, c); return p ? p - BFCH : 0; }
uint8_t fw(char c) {                                       // a letter's width in the current font
  if (!font) return cw(c);
  uint8_t g = bglyph(c); return pgm_read_byte((font == 1 ? BF0W : BF1W) + g);
}
void fch(int16_t x, int16_t y, char c, uint8_t colour) {   // a letter in the current font
  if (!font) { ch(x, y, c, colour); return; }
  uint8_t g = bglyph(c), w = pgm_read_byte((font == 1 ? BF0W : BF1W) + g); uint16_t o = pgm_read_word((font == 1 ? BF0O : BF1O) + g);
  const uint16_t* C = font == 1 ? BF0C : BF1C;
  for (uint8_t i = 0; i < w; i++) { uint16_t b = pgm_read_word(C + o + i); for (uint8_t r = 0; b; r++, b >>= 1) if (b & 1) ab.drawPixel(x + i, y + r, colour); }
}
const uint8_t LH[3] = { 8, 10, 12 };
// draw the first n letters of s (in RAM) from x,y, in the current font
void say(int16_t x, int16_t y, const char* s, uint16_t n, uint8_t colour = WHITE) {
  int16_t cx = x;
  for (uint16_t i = 0; i < n && s[i]; i++) {
    char c = s[i];
    if (c == '\n') { cx = x; y += LH[font]; continue; }
    if (c == '\r') { y += LH[font] / 2; continue; }        // (half a line between two parts of a long page)
    fch(cx, y, c, colour);
    cx += fw(c) + 1;
  }
}
void sayP(int16_t x, int16_t y, const char* s, uint8_t colour = WHITE) { char b[24]; strncpy_P(b, s, 23); b[23] = 0; uint8_t f = font; font = 0; say(x, y, b, 99, colour); font = f; }
void centreP(int8_t y, const char* s, uint8_t cx = 64) { char b[24]; strncpy_P(b, s, 23); b[23] = 0; uint8_t f = font; font = 0; say(cx - textW(b) / 2, y, b, 99); font = f; }


// ------------------------------------------------------------------------------------------------ the Oracle himself
bool seeing;                                               // his third eye open
void flame1(uint8_t x, uint8_t y, uint8_t c) {
  uint8_t f = (tick / 5 + (tick >> 7)) % 3;
  int8_t lean = f == 1 ? -1 : f == 2 ? 1 : 0;
  ab.drawFastVLine(x - 1, y - 1, 2, c);
  for (uint8_t k = 0; k < 6; k++) { uint8_t w = k < 1 ? 1 : k < 3 ? 2 : 3; ab.drawFastHLine(x - 2 + (k < 3 ? lean : 0) + (w < 3), y - 2 - k + (k > 3), w, c); }
  ab.drawPixel(x - 1 + lean, y - 8 - (f == 0), c);
}
void flame(uint8_t x, uint8_t y, uint8_t c = WHITE) {      // a candle flame, flickering (x, y: the bottom of the wick), edged so it shows on light or dark
  for (uint8_t k = 0; k < 4; k++) flame1(x + (k == 0) - (k == 1), y + (k == 2) - (k == 3), !c);
  flame1(x, y, c);
}
void drawOracle() {
  const uint8_t* p = ORACLE; uint8_t x = 0, pg = 0;        // (packed: runs of solid bytes stored as the byte and a count)
  while (pg < 8) { uint8_t b = pgm_read_byte(p++), n = (b == 0 || b == 255) ? pgm_read_byte(p++) : 1; while (n--) { ab.sBuffer[pg * 128 + x] = b; if (++x == 48) { x = 0; pg++; } } }
  uint8_t t = tick % 233;                                  // his eyes: two glowing slits, now and then a slow blink
  if (seeing) { ab.fillRect(EYE_L, EYE_Y - 1, 3, 2, WHITE); ab.fillRect(EYE_R, EYE_Y - 1, 3, 2, WHITE); }
  else if (t > 6) { ab.drawFastHLine(EYE_L, EYE_Y, 3, WHITE); ab.drawFastHLine(EYE_R, EYE_Y, 3, WHITE); }
  else if (t == 3 || t == 4) { ab.drawPixel(EYE_L + 1, EYE_Y, WHITE); ab.drawPixel(EYE_R + 1, EYE_Y, WHITE); }
  if (seeing) {                                            // the third eye: shut, or wide open when he sees
    for (uint8_t k = 0; k < 4; k++) ab.drawFastHLine(THIRD_X - 3 + k, THIRD_Y - k, 7 - 2 * k, WHITE), ab.drawFastHLine(THIRD_X - 3 + k, THIRD_Y + k, 7 - 2 * k, WHITE);
    ab.drawPixel(THIRD_X, THIRD_Y, BLACK); if (tick & 16) ab.drawPixel(THIRD_X, THIRD_Y - 1, BLACK);
  } else ab.drawFastHLine(THIRD_X - 2, THIRD_Y, 5, WHITE);
  flame(FLAME_X, FLAME_Y, BLACK);                            // (black here: on his dark robe it shows up pale)
}

// ------------------------------------------------------------------------------------------------ what he says
// Every page he can say is on the FX chip (made by art/pages.py): an index of where each starts, then the words.
// A * at the start of a page opens his third eye.
char buf[200]; uint16_t shown, blen;                       // what he is saying now, and how much of it is out
struct Date { uint8_t d, m; uint16_t y; };
Date born2; uint8_t two, s2, a2, e2, l2, rating, pts, vr[4]; uint16_t doy, rk, rk2;   // playing as two: player 2's sign, animal, life path, and how common each birthday is
void startPage() {
  if ((uint8_t)buf[0] >= 0x80) { static const uint8_t PTS[] = { 25, 19, 13, 5 }; rating = buf[0] & 0x7F; pts += PTS[rating & 3]; vr[rating >> 2] = rating & 3; memmove(buf, buf + 1, sizeof buf - 1); }   // (a match page: how good, in its first byte)
  seeing = buf[0] == '*'; if (seeing) { memmove(buf, buf + 1, sizeof buf - 1); snd.tones(SEE); }
  font = 0; if ((uint8_t)buf[0] < 16) { font = (buf[0] - 1) & 3; memmove(buf, buf + 1, sizeof buf - 1); }
  blen = strlen(buf); shown = 0;
}
void loadPage(uint16_t id) {
  uint8_t o[3]; FX::readDataBytes((uint24_t)id * 3, o, 3);
  FX::readDataBytes(o[0] | (uint16_t)o[1] << 8 | (uint24_t)o[2] << 16, (uint8_t*)buf, sizeof buf - 1); buf[sizeof buf - 1] = 0;
  startPage();
}
void pcat(char*& o, const char* s) { char c; while ((c = pgm_read_byte(s++))) *o++ = c; }
void ncat(char*& o, uint32_t n, bool commas = false) {     // a number, with commas if you like: 1,372,089,600
  char d[14]; uint8_t i = 0;
  do { if (commas && i % 4 == 3) d[i++] = ','; d[i++] = '0' + n % 10; n /= 10; } while (n);
  while (i) *o++ = d[--i];
}

// ------------------------------------------------------------------------------------------------ dates
struct Save { Date today; uint8_t ok; } sv;                 // today's date, remembered (the Arduboy has no clock)
Date born;
bool leap(uint16_t y) { return (y % 4 == 0 && y % 100) || y % 400 == 0; }
uint8_t monthDays(uint8_t m, uint16_t y) { return m == 2 ? 28 + leap(y) : 30 + ((m + (m > 7)) & 1); }
int32_t dayNum(const Date& t) {                            // days since 1 March 2000 (any fixed day will do)
  int16_t y = t.y - (t.m <= 2); uint8_t mp = (t.m + 9) % 12;
  return (int32_t)(y - 2000) * 365 + (y - 2000 + 400) / 4 - (y - 2000 + 400) / 100 + (y - 2000 + 400) / 400 - 97 + (153 * mp + 2) / 5 + t.d - 1;
}
bool before(const Date& a, const Date& b) { return a.y != b.y ? a.y < b.y : a.m != b.m ? a.m < b.m : a.d < b.d; }

// the reading: the pages he says, in order (numbers from 60000 are worked out as he goes)
enum { D_AGE = 60000, D_HEART, D_MOON, D_BDAY, D_SUM, D_MAGE, D_MSCORE, D_DUO, D_MWORD };
const char T0[] PROGMEM = "STAR SIGNS", T1[] PROGMEM = "CHINESE", T2[] PROGMEM = "ELEMENTS", T3[] PROGMEM = "LIFE PATHS";
const char* const PARTS[] PROGMEM = { T0, T1, T2, T3 };   // (what a match page checked)
const char W0[] PROGMEM = "GREAT", W1[] PROGMEM = "GOOD", W2[] PROGMEM = "OK", W3[] PROGMEM = "POOR";
const char* const WORDS[] PROGMEM = { W0, W1, W2, W3 };   // (how well it matched)
enum { V_ME, V_HOUR, V_HEART, V_MOON, V_CAKE, V_CAL, V_GEM, V_PAPER, V_STARS, V_GLYPH, V_LANTERN, V_BEAST, V_FLOWER, V_ELEM,
       V_MIRROR, V_MATCH, V_LUCKY, V_FRIENDS, V_REEL, V_GEN0, V_GEN1, V_GEN2, V_GEN3, V_TV, V_CLOCK, V_RANK, V_PARTY, V_VERDICT, V_THERMO };   // what's shown on the left: him, or a vision
uint16_t pages[32]; uint8_t vis[32], nPages, pi, countT;
uint16_t age, untilBday; uint32_t alive; uint8_t wday, sgn, animal, elem, lifeIdx, gen;
uint32_t upTo(uint32_t v) { return countT >= 60 ? v : v / 60 * countT; }   // (the numbers count up as he says them)
uint8_t level() {                                          // the score climbing: fast at first, then a slow crawl to the end (4 seconds)
  uint8_t s = pts > 99 ? 99 : pts; uint16_t r = countT < 240 ? 240 - countT : 0;
  return s - (uint32_t)s * r * r / 57600;
}
void dynPage(uint16_t k) {                                 // the pages with your own numbers in
  char* o = buf;
  if (k == D_AGE) {
    if (age) { pcat(o, PSTR("YOU ARE\n")); ncat(o, age); pcat(o, age == 1 ? PSTR(" YEAR OLD!") : PSTR(" YEARS OLD!")); }
    else pcat(o, PSTR("NOT EVEN ONE\nYET. HI, BABY!"));
    pcat(o, PSTR("\n\nTHAT IS\n")); ncat(o, upTo(alive), true); pcat(o, PSTR(" DAYS!"));
  } else if (k == D_HEART) { pcat(o, PSTR("YOUR HEART HAS\nBEATEN ABOUT\n")); ncat(o, upTo(alive * 100800), true); pcat(o, PSTR("\nTIMES. WOW!")); }
  else if (k == D_MOON) { pcat(o, PSTR("YOU HAVE SEEN\n")); ncat(o, upTo(alive * 1000 / 29531), true); pcat(o, PSTR("\nFULL MOONS!")); }
  else if (k == D_MAGE) {
    int32_t g = dayNum(born) - dayNum(born2);
    if (!g) pcat(o, PSTR("BORN ON THE\nSAME DAY!\n\nTWINS?"));
    else { pcat(o, PSTR("PLAYER ")); *o++ = g < 0 ? '1' : '2'; pcat(o, PSTR(" IS\nOLDER BY\n")); if (g < 0) g = -g; ncat(o, g, true); pcat(o, g == 1 ? PSTR(" DAY!") : PSTR(" DAYS!")); }
  } else if (k == D_MSCORE) {
    uint8_t s = pts > 99 ? 99 : pts; pcat(o, PSTR("COMPATIBILITY:\n")); ncat(o, level()); pcat(o, PSTR(" OUT OF 100\n\n"));
    if (countT >= 240) { pcat(o, PSTR("A ")); pcat(o, (const char*)pgm_read_ptr(WORDS + (s < 80) + (s < 62) + (s < 44))); pcat(o, PSTR(" MATCH.")); }
  }
  else {
    if (!untilBday) pcat(o, PSTR("IT'S YOUR\nBIRTHDAY TODAY!\n\nHAPPY\nBIRTHDAY!"));
    else { pcat(o, PSTR("YOUR NEXT\nBIRTHDAY IS IN\n")); ncat(o, untilBday); pcat(o, untilBday == 1 ? PSTR(" DAY.\n\nYOU'LL BE ") : PSTR(" DAYS.\n\nYOU'LL BE ")); ncat(o, age + 1); *o++ = '!'; }
  }
  *o = 0; blen = o - buf;
}
void traits() {                                            // work everything out for whoever's birthday is in born
  Date& t = sv.today;
  int32_t b = dayNum(born); alive = dayNum(t) - b;
  wday = (uint8_t)((b % 7 + 7 + 2) % 7);                   // (1 March 2000 was a Wednesday; 0 is Monday)
  age = t.y - born.y - before(t, Date{ born.d, born.m, t.y });
  Date nb = { born.d, born.m, t.y };
  if (born.m == 2 && born.d == 29 && !leap(t.y)) { nb.d = 1; nb.m = 3; }   // (a leap day birthday is kept on March 1st)
  if (before(nb, t)) { nb.y++; if (born.m == 2 && born.d == 29) { nb.d = leap(nb.y) ? 29 : 1; nb.m = leap(nb.y) ? 2 : 3; } }
  untilBday = dayNum(nb) - dayNum(t);
  uint8_t m = born.m - 1; sgn = born.d >= pgm_read_byte(SIGN_START + m) ? (m + 1) % 12 : m;   // (0 is Capricorn)
  uint16_t cy = born.y - ((born.m - 1) * 31 + born.d < pgm_read_byte(CNY + born.y - 1946));   // (the Chinese year starts at New Year)
  animal = (cy - 4) % 12; elem = (cy - 4) % 10 / 2;
  uint16_t s = 0, vs[3] = { born.d, born.m, born.y }; for (uint16_t v : vs) while (v) { s += v % 10; v /= 10; }   // (every digit of the date added up)
  while (s > 9 && s != 11 && s != 22 && s != 33) { uint8_t r = 0; while (s) { r += s % 10; s /= 10; } s = r; }
  lifeIdx = 0; while (pgm_read_byte(LIFEPATHS + lifeIdx) != s) lifeIdx++;
  gen = 0; while (gen < 5 && born.y - 1900 >= pgm_read_byte(GEN_FROM + gen + 1)) gen++;
  doy = dayNum(Date{ born.d, born.m, 2000 }) - dayNum(Date{ 1, 1, 2000 });   // (0 to 365, counting the leap day)
  uint8_t r[2]; FX::readDataBytes(FX_RANKS + doy * 2, r, 2); rk = r[0] | r[1] << 8;
}
void readingFor() {                                        // line up what he'll say about you
  traits(); nPages = 0; uint8_t m = born.m - 1;
  auto add = [](uint16_t p, uint8_t v = V_ME) { vis[nPages] = v; pages[nPages++] = p; };
  add(P_OPEN); add(P_WEEK + wday, V_CAL); add(D_AGE, V_HOUR); add(D_HEART, V_HEART); add(D_MOON, V_MOON); add(D_BDAY, V_CAKE);
  add(P_RANK + doy, V_RANK); add(P_SPECIAL + doy, V_PARTY);
  add(P_SIGN + sgn * 5, V_STARS); add(P_SIGN + sgn * 5 + 1, V_GLYPH); add(P_SIGN + sgn * 5 + 2, V_MIRROR); add(P_SIGN + sgn * 5 + 3, V_MATCH); add(P_SIGN + sgn * 5 + 4, V_LUCKY);
  add(P_MONTH + m * 2, V_GEM); add(P_MONTH + m * 2 + 1, V_FLOWER);
  add(P_CHINA + elem * 12 + animal, V_LANTERN); add(P_ANIMAL + animal, V_BEAST); add(P_ELEM + elem, V_ELEM); add(P_FRIEND + animal, V_FRIENDS);
  add(P_LIFE + lifeIdx, V_REEL);
  for (uint8_t i = 0; i < 4; i++) add(P_GEN + gen * 4 + i, V_GEN0 + i);
  uint8_t k[6] = { 0, 1, 2, 3, 4, 5 }; for (uint8_t i = 0; i < 3; i++) { uint8_t j = i + random(6 - i), t = k[i]; k[i] = k[j]; k[j] = t; }   // (3 of the year's 6 facts, different each time)
  uint16_t yp = P_YEAR + (born.y - 1946) * 6; add(yp + k[0], V_PAPER); add(yp + k[1], V_TV); add(yp + k[2], V_CLOCK);
  add(D_SUM); add(P_END);
}
void matchFor() {                                          // two of you: work out player 2, then player 1, and line up the match
  Date p1 = born; born = born2; traits(); s2 = sgn; a2 = animal; e2 = elem; l2 = lifeIdx; rk2 = rk; pts = 0;
  born = p1; traits(); nPages = 0;
  auto add = [](uint16_t p, uint8_t v = V_ME) { vis[nPages] = v; pages[nPages++] = p; };
  add(P_MOPEN);
  add(P_MSIGN + sgn * 12 + s2, V_STARS); add(P_MSIGNWHY + sgn * 12 + s2, V_VERDICT);
  add(P_MANIMAL + animal * 12 + a2, V_LANTERN); add(P_MANIMALWHY + animal * 12 + a2, V_VERDICT);
  add(P_MELEM + elem * 5 + e2, V_VERDICT);
  add(P_MLIFE + lifeIdx * 12 + l2, V_REEL); add(P_MLIFEWHY + lifeIdx * 12 + l2, V_VERDICT);
  add(D_MAGE, V_HOUR); add(P_MRARE + (rk == rk2 ? 0 : rk > rk2 ? 1 : 2), V_RANK); add(P_MTRUTH); add(D_MSCORE, V_THERMO); add(D_MWORD); add(D_DUO); add(P_MEND);
}

// ------------------------------------------------------------------------------------------------ the screens
enum { TITLE, ASK, ENTER, READ };
uint8_t scr = TITLE, asking, field, hello;                 // asking: 0 today's date, 1 your (or player 1's) birthday, 2 player 2's
Date entry;
void showPage();
bool mirrored();
void prompt() { if (tick & 32) Sprites::drawSelfMasked(mirrored() ? 63 : 114, 50, BBUTTON, 0); }   // B to go on: bottom right of the words, blinking
const uint8_t MONTHBARS[12] PROGMEM = { 6, 10, 11, 8, 13, 24, 29, 32, 32, 20, 15, 18 };   // (U.S. births by month, tallest the most)
const char WD[] PROGMEM = "MONTUEWEDTHUFRISATSUN";
void bigWord(int16_t x, int16_t y, const char* s, uint8_t colour) { for (uint8_t i = 0; s[i]; i++) { ch(x, y, s[i], colour, 2); x += cw(s[i]) * 2 + 2; } }
const uint8_t BAYER[] PROGMEM = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
void fadeIn(uint8_t t) {                                   // a vision seeping out of the dark over its first 16 frames
  if (t >= 16) return;
  for (uint8_t y = 0; y < 64; y++) for (uint8_t x = 0; x < 48; x++) if (pgm_read_byte(BAYER + (y & 3) * 4 + (x & 3)) >= t) ab.drawPixel(x, y, BLACK);
}
const int8_t SWAY[] PROGMEM = { 0, 1, 2, 2, 3, 2, 2, 1, 0, -1, -2, -2, -3, -2, -2, -1 };
void stars() {                                             // your constellation, drawing itself star by star, line by line
  uint16_t at = pgm_read_word(STARAT + sgn); const uint8_t* m = STARMAP + at;
  uint8_t ns = pgm_read_byte(m), nl = pgm_read_byte(m + 1); const uint8_t* xy = m + 2; const uint8_t* ln = xy + ns * 2;
  for (uint8_t i = 0; i < 14; i++) { uint8_t r = i * 37 + 11, q = i * 23 + 5; if ((tick + i * 13) % 90 > 3) ab.drawPixel(r % 47, 4 + q % 56, WHITE); }   // (the faint sky behind)
  uint16_t drawn = countT < 255 ? countT : 255;           // 6 frames a line
  for (uint8_t i = 0; i < nl; i++) {
    if (drawn < i * 6) break;
    uint8_t a = pgm_read_byte(ln + i * 2), b = pgm_read_byte(ln + i * 2 + 1);
    int16_t x0 = pgm_read_byte(xy + a * 2), y0 = pgm_read_byte(xy + a * 2 + 1), x1 = pgm_read_byte(xy + b * 2), y1 = pgm_read_byte(xy + b * 2 + 1);
    uint8_t k = drawn - i * 6 >= 6 ? 6 : drawn - i * 6;
    ab.drawLine(x0, y0, x0 + (x1 - x0) * k / 6, y0 + (y1 - y0) * k / 6, WHITE);
    for (uint8_t e = 0; e < 2; e++) {                      // the stars it joins, lit as the line reaches them
      if (e && k < 6) break;
      int16_t x = e ? x1 : x0, y = e ? y1 : y0; ab.fillRect(x - 1, y - 1, 3, 3, BLACK); ab.drawPixel(x, y, WHITE);
      uint8_t tw = (tick + (e ? b : a) * 17) % 60;
      ab.drawPixel(x - 1, y, WHITE); ab.drawPixel(x + 1, y, WHITE); ab.drawPixel(x, y - 1, WHITE); ab.drawPixel(x, y + 1, WHITE);
      if (tw < 6) { ab.drawPixel(x - 2, y, WHITE); ab.drawPixel(x + 2, y, WHITE); ab.drawPixel(x, y - 2, WHITE); ab.drawPixel(x, y + 2, WHITE); }
    }
  }
  if (sgn == 4) for (uint8_t i = 8; i < 11; i++) ab.drawPixel(pgm_read_byte(xy + i * 2), pgm_read_byte(xy + i * 2 + 1), WHITE);   // (the Pleiades, the Bull's little cluster)
}
void heart(int16_t x, int16_t y, uint8_t r) { ab.fillCircle(x - r / 2, y, r / 2 + 1, WHITE); ab.fillCircle(x + r / 2, y, r / 2 + 1, WHITE); ab.fillTriangle(x - r - 1, y + 1, x + r + 1, y + 1, x, y + r + 3, WHITE); }
bool mirrored() { return scr == READ && vis[pi] != V_ME && pi % 3 == 2; }   // (every third picture swaps sides: words left, picture right)
void inset() {                                             // slide the picture into place, clear of the border: 4 pixels in, or over to the right
  uint8_t to = mirrored() ? 76 : 4;
  for (uint8_t pg = 0; pg < 8; pg++) { uint8_t* r = ab.sBuffer + pg * 128; memmove(r + to, r, 48); memset(r, 0, to); }
}
void drawPanel() {                                         // the left of the screen: him, or what he sees
  uint8_t v = scr == READ ? vis[pi] : V_ME;
  if (v == V_ME) { drawOracle(); inset(); return; }
  uint8_t t = countT;
  switch (v) {
    case V_HOUR: FX::drawBitmap(8, 10, FX_HOURGLASS, tick / 20 % 4, dbmNormal); break;
    case V_HEART: FX::drawBitmap(10, 19, FX_HEART, tick % 50 < 8 || (tick % 50 > 12 && tick % 50 < 18) ? 0 : 1, dbmNormal); break;   // (ba-dum)
    case V_MOON: FX::drawBitmap(9, 17, FX_MOON, t < 60 ? t / 4 % 8 : tick / 16 % 8, dbmNormal); break;   // (spinning through the phases)
    case V_CAKE: FX::drawBitmap(6, 28, FX_CAKE, 0, dbmNormal); flame(24, 30); break;
    case V_CAL: {                                          // a calendar, its pages flipping to your day
      uint8_t d = t < 56 ? (wday + 1 + t / 8) % 7 : wday;
      ab.fillRect(6, 12, 36, 40, WHITE); ab.fillRect(6, 12, 36, 8, BLACK); ab.drawRect(6, 12, 36, 40, WHITE);
      ab.fillCircle(15, 13, 2, WHITE); ab.fillCircle(33, 13, 2, WHITE);
      char w[4]; for (uint8_t i = 0; i < 3; i++) w[i] = pgm_read_byte(WD + d * 3 + i); w[3] = 0;
      uint8_t ww = 0; for (uint8_t i = 0; i < 3; i++) ww += cw(w[i]) * 2 + 2;
      bigWord(24 - ww / 2 + 1, 28, w, BLACK);
      if (t < 56 && t % 8 < 4) ab.drawFastHLine(7, 20 + t % 8 * 8, 34, BLACK);   // (a page tearing away)
    } break;
    case V_GEM: {                                          // your birthstone, catching the candlelight
      uint8_t g = (born.m - 1) * 2, k = tick % 120;
      FX::drawBitmap(8, 16, FX_GEMS, g + (k < 10), dbmNormal);
      if (k > 3 && k < 14) { uint8_t r = k < 9 ? k - 3 : 14 - k; ab.drawFastHLine(14 - r, 20, 2 * r + 1, WHITE); ab.drawFastVLine(14, 20 - r, 2 * r + 1, WHITE); }
    } break;
    case V_PAPER: {                                        // an old newspaper drops in, your year on its front
      int8_t y = t < 19 && vis[pi - 1] != V_PAPER ? -50 + t * 3 : 7;   // (only the first time)
      FX::drawBitmap(1, y, FX_PAPER, 0, dbmNormal);
      char yr[5]; char* o = yr; ncat(o, born.y); *o = 0; bigWord(5, y + 15, yr, BLACK);
    } break;
    case V_STARS: stars(); break;
    case V_GLYPH: {                                        // your sign's mark in a ring, your ruling planet circling it
      FX::drawBitmap(6, 14, FX_GLYPHS, sgn, dbmNormal);
      uint8_t a = tick / 3 % 16; int8_t dx = pgm_read_byte(SWAY + a) * 7, dy = pgm_read_byte(SWAY + (a + 4) % 16) * 7;
      ab.fillCircle(24 + dx, 32 + dy, 3, BLACK); ab.fillCircle(24 + dx, 32 + dy, 2, WHITE);
      fadeIn(t);
    } break;
    case V_LANTERN: {                                      // a paper lantern swinging, your animal written on it
      int8_t sw = pgm_read_byte(SWAY + tick / 6 % 16), lag = pgm_read_byte(SWAY + (tick / 6 + 14) % 16);
      ab.drawLine(24, 4, 24 + sw, 10, WHITE);
      FX::drawBitmap(10 + sw, 10, FX_LANTERNS, animal, dbmNormal);
      for (int8_t k = -1; k <= 1; k++) ab.drawLine(24 + sw + k, 44, 24 + sw + lag + k * 2, 54, WHITE);   // (its tassel trailing behind)
      fadeIn(t);
    } break;
    case V_BEAST: FX::drawBitmap(4, 16 + (tick / 30 % 2), FX_BEASTS, animal, dbmNormal); fadeIn(t / 2); break;
    case V_ELEM: FX::drawBitmap(4, 14, FX_ELEMS, elem * 4 + (elem == 2 ? (t < 36 ? t / 12 : 3) : tick / (elem == 3 ? 5 : 8) % 4), dbmNormal); fadeIn(t); break;
    case V_MIRROR: FX::drawBitmap(9, 9, FX_MIRROR, tick / 8 % 4, dbmNormal); break;   // a mirror, a glint sweeping across it
    case V_MATCH: {                                       // two hearts drifting together
      int8_t d = t < 30 ? 30 - t : 0, b = (tick / 12) & 1;
      heart(14 - d / 3, 30 - b, 9); heart(34 + d / 3, 30 + b, 9);
      if (!d && (tick & 16)) for (uint8_t k = 0; k < 4; k++) ab.drawPixel(24 + (k & 1 ? 3 : -3), 12 + (k & 2 ? 3 : -3), WHITE);
    } break;
    case V_LUCKY: {                                       // a four-leaf clover turning, your lucky number rolling in its middle
      FX::drawBitmap(2, 6, FX_CLOVER, tick / 10 % 4, dbmNormal);
      uint8_t n = t < 40 ? (t / 3 * 7) % 9 + 1 : pgm_read_byte(LUCKY + sgn); char b[3]; char* o = b; ncat(o, n); *o = 0;
      bigWord(24 - textW(b), 22, b, WHITE);
    } break;
    case V_FRIENDS: {                                     // your animal and its two best friends, joined in a triangle
      const uint8_t X[3] = { 24, 9, 39 }, Y[3] = { 15, 48, 48 }; uint8_t a[3] = { animal, (uint8_t)((animal + 4) % 12), (uint8_t)((animal + 8) % 12) };
      for (uint8_t k = 0; k < 3; k++) { uint8_t j = (k + 1) % 3, L = t < 40 ? t * 255 / 40 : 255; ab.drawLine(X[k], Y[k], X[k] + (X[j] - X[k]) * L / 255, Y[k] + (Y[j] - Y[k]) * L / 255, WHITE); }
      for (uint8_t k = 0; k < 3; k++) { ab.fillCircle(X[k], Y[k], 9, BLACK); ab.drawCircle(X[k], Y[k], 9, WHITE); if (k == 0) ab.drawCircle(X[k], Y[k], 10, WHITE); FX::drawBitmap(X[k] - 6, Y[k] - 6, FX_ZCHARS, a[k], dbmNormal); }
    } break;
    case V_REEL: {                                        // a slot-machine reel, slowing down to land on your number
      ab.drawRoundRect(3, 14, 42, 38, 4, WHITE); ab.drawRoundRect(5, 16, 38, 34, 3, WHITE);
      uint8_t n = pgm_read_byte(LIFEPATHS + lifeIdx), spin = t < 50 ? (t < 30 ? t : 30 + (t - 30) / 3) : 0;
      char b[3]; char* o = b; ncat(o, spin ? (spin * 7) % 9 + 1 : n); *o = 0;
      int16_t w = textW(b) * 4; ch(24 - w / 2, 21 + (spin ? (t & 3) * 2 - 3 : 0), b[0], WHITE, 4); if (b[1]) ch(24 - w / 2 + cw(b[0]) * 4 + 4, 21, b[1], WHITE, 4);
      if (!spin && (tick & 16)) { ab.drawPixel(8, 19, WHITE); ab.drawPixel(39, 46, WHITE); }
    } break;
    case V_GEN0: { int16_t y = t < 16 ? -32 + t * 3 : 16 - (t < 24 ? (t - 16) / 2 : 0); FX::drawBitmap(8, y, FX_GENICON, gen * 4 + tick / 10 % 4, dbmNormal); } break;   // (dropping in)
    case V_GEN1: case V_TV: {                             // an old TV with your generation's icon, or your year, on it
      ab.drawRoundRect(1, 10, 46, 40, 4, WHITE); ab.drawRoundRect(3, 12, 42, 36, 3, WHITE);
      ab.drawLine(24, 10, 16, 4, WHITE); ab.drawLine(24, 10, 32 + ((tick >> 5) & 1), 4, WHITE); ab.drawLine(10, 50, 7, 55, WHITE); ab.drawLine(37, 50, 40, 55, WHITE);
      if (v == V_TV) { char yr[5]; char* o = yr; ncat(o, born.y); *o = 0; bigWord(6, 23, yr, WHITE); }
      else FX::drawBitmap(8, 14, FX_GENICON, gen * 4 + tick / 10 % 4, dbmNormal);
      if (t < 20) for (uint8_t k = 0; k < 30; k++) ab.drawPixel(5 + random(38), 14 + random(32), (k & 1) ? WHITE : BLACK);   // (static as it warms up)
    } break;
    case V_GEN2: {                                        // a polaroid photo, developing
      ab.drawRect(5, 5, 38, 51, WHITE); ab.drawRect(7, 7, 34, 34, WHITE);   // (a white card, thick at the bottom, the photo framed in it)
      FX::drawBitmap(8, 8, FX_GENICON, gen * 4 + 3, dbmNormal);        // (your generation's icon in the photo: its last frame, the phone open, the apps all lit)
      if (t < 32) for (uint8_t y = 8; y < 40; y++) for (uint8_t x = 8; x < 40; x++) if (pgm_read_byte(BAYER + (y & 3) * 4 + (x & 3)) >= t / 2) ab.drawPixel(x, y, WHITE);   // (slowly coming through)
    } break;
    case V_GEN3: {                                        // your icon bouncing, confetti falling
      FX::drawBitmap(8, 22 - abs((int8_t)((tick / 2) % 16) - 8), FX_GENICON, gen * 4 + tick / 10 % 4, dbmNormal);
      for (uint8_t k = 0; k < 10; k++) { uint8_t x = (k * 19 + 5) % 46, y = 4 + (tick / (1 + k % 3) + k * 13) % 56; ab.drawFastHLine(x, y, 2, WHITE); }
    } break;
    case V_RANK: {                                        // how many babies are born each month: yours blinks
      for (uint8_t i = 0; i < 12; i++) {
        uint8_t h = pgm_read_byte(MONTHBARS + i); if (t < 40) h = h * t / 40;   // (the bars grow)
        if (i != born.m - 1 || tick & 16) ab.fillRect(7 + i * 3, 46 - h, 2, h, WHITE);
      }
      ab.drawFastHLine(5, 47, 39, WHITE);
      uint8_t x = 8 + (born.m - 1) * 3; ab.drawLine(x - 2, 9, x, 11, WHITE); ab.drawLine(x + 2, 9, x, 11, WHITE);   // (an arrow over your month)
      sayP(11, 50, PSTR("BIRTHS"));
    } break;
    case V_PARTY:                                         // something special on your day: a burst of rays round the date
      {
        for (uint8_t a = 0; a < 16; a++) {
          int8_t dx = (int8_t)pgm_read_byte(SWAY + (a + tick / 6) % 16), dy = (int8_t)pgm_read_byte(SWAY + (a + 4 + tick / 6) % 16);
          ab.drawLine(24 + dx * 4, 30 + dy * 4, 24 + dx * (a & 1 ? 5 : 6), 30 + dy * (a & 1 ? 5 : 6), WHITE);
        }
        ab.fillCircle(24, 30, 10, WHITE);
        char d[3] = { char(born.d < 10 ? '0' + born.d : '0' + born.d / 10), char(born.d < 10 ? 0 : '0' + born.d % 10), 0 };
        uint8_t w = 0; for (uint8_t i = 0; d[i]; i++) w += cw(d[i]) * 2 + 2;
        bigWord(25 - w / 2, 24, d, BLACK);
      }
      break;
    case V_VERDICT: {                                     // a match: what was checked, and the verdict in bold
      char b[12]; strcpy_P(b, (const char*)pgm_read_ptr(PARTS + (rating >> 2))); say(24 - textW(b) / 2, 14, b, 99);
      strcpy_P(b, (const char*)pgm_read_ptr(WORDS + (rating & 3))); font = 2; uint8_t w = 0; for (uint8_t i = 0; b[i]; i++) w += fw(b[i]) + 1;
      say(24 - w / 2, 25, b, 99); font = 0;
      say(10, 40, "MATCH", 99);
    } break;
    case V_THERMO: {                                      // a thermometer filling slowly to your score
      uint8_t h = level() * 36 / 99;
      ab.drawRoundRect(19, 4, 11, 44, 5, WHITE); ab.drawCircle(24, 51, 7, WHITE); ab.fillCircle(24, 51, 5, WHITE);
      ab.fillRect(22, 46 - h, 5, h + 2, WHITE);
      if (t >= 240 && t < 252 && (t & 2)) ab.drawRoundRect(15, 0, 19, 60, 6, WHITE);   // (the reveal: a flash round the glass)
      for (uint8_t k = 1; k < 10; k++) ab.drawFastHLine(31, 46 - k * 4, 2 + (k == 5) * 2, WHITE);   // (marks every 10, a longer one at 50)
    } break;
    case V_CLOCK: {                                       // a clock spinning backwards to the year you were born
      ab.drawCircle(24, 24, 19, WHITE); ab.drawCircle(24, 24, 18, WHITE);
      for (uint8_t k = 0; k < 12; k++) { uint8_t a = k * 16 / 12; ab.drawPixel(24 + (int8_t)pgm_read_byte(SWAY + a) * 5, 24 + (int8_t)pgm_read_byte(SWAY + (a + 4) % 16) * 5, WHITE); }
      uint8_t sp = t < 60 ? (60 - t) / 4 + 1 : 0, ha = (uint8_t)(-(int16_t)tick * sp / 3) & 15, ma = (uint8_t)(-(int16_t)tick * sp) & 15;
      ab.drawLine(24, 24, 24 + (int8_t)pgm_read_byte(SWAY + ha) * 3, 24 - (int8_t)pgm_read_byte(SWAY + (ha + 4) % 16) * 3, WHITE);
      ab.drawLine(24, 24, 24 + (int8_t)pgm_read_byte(SWAY + ma) * 5, 24 - (int8_t)pgm_read_byte(SWAY + (ma + 4) % 16) * 5, WHITE);
      char yr[5]; char* o = yr; ncat(o, born.y); *o = 0; if (!sp) bigWord(6, 45, yr, WHITE);
    } break;
    case V_FLOWER: FX::drawBitmap(4, 4, FX_FLOWERS, (born.m - 1) * 4 + (t < 45 ? t / 15 : 3), dbmNormal); break;   // (blooming)
  }
  inset();
}
bool backable() { return (scr == READ && !pi) || (scr == ASK && asking == 2 && !hello); }   // (just after a birthday goes in: A goes back to fix it)
void talk() {                                              // him on the left (or a vision), his words appearing on the right
  drawPanel();
  uint8_t n = 1, hl = 0; for (uint8_t i = 0; i < blen; i++) { if (buf[i] == '\n') n++; if (buf[i] == '\r') hl++; }
  const uint8_t g = font ? LH[font] - 2 : 6;
  int16_t tall = (n - 1) * LH[font] + hl * (LH[font] / 2) + g, top = 4 + ((scr == ASK && hello) || backable() ? 38 - tall : 56 - tall) / 2, y = 0; uint8_t lw = 0;
  for (uint8_t i = 0; i <= blen; i++) {                     // (any long line low enough to hit the B in the corner lifts the words up)
    char c = buf[i];
    if (i == blen || c == '\n') { if (lw > (mirrored() ? 55 : 56) && top + y + g > 47) top = 47 - y - g; y += LH[font]; lw = 0; }
    else if (c == '\r') y += LH[font] / 2; else lw += fw(c) + 1;
  }
  say(mirrored() ? 5 : 55, top, buf, shown);   // (centred top to bottom)
  if (backable()) { Sprites::drawSelfMasked(55, 50, ABUTTON, 0); sayP(66, 51, PSTR("BACK")); }
  if (shown < blen && tick % 3 == 0) { char c = buf[shown++]; if (c > ' ' && (shown < 2 || buf[shown - 2] <= ' ')) snd.tone(500 + random(150), 6); }   // (a soft tick at the start of each word)
}
bool talked() { return shown >= blen; }
bool pressedB() { return ab.justPressed(B_BUTTON); }
const char MON[] PROGMEM = "JANFEBMARAPRMAYJUNJULAUGSEPOCTNOVDEC";
uint8_t held;
bool repeat(uint8_t b) { if (ab.justPressed(b)) { held = 0; return true; } if (ab.pressed(b) && ++held > 20 && held % 4 == 0) return true; return false; }   // (hold to whizz through years)
void enterScreen() {                                       // a date in big letters: left and right pick day, month or year; up and down change it
  centreP(7, !asking ? PSTR("TODAY'S DATE") : !two ? PSTR("THE DAY YOU WERE BORN") : asking == 1 ? PSTR("PLAYER 1'S BIRTHDAY") : PSTR("PLAYER 2'S BIRTHDAY"));
  char b[12]; char* o = b;
  if (entry.d < 10) *o++ = '0'; ncat(o, entry.d); *o++ = ' '; for (uint8_t i = 0; i < 3; i++) *o++ = pgm_read_byte(MON + (entry.m - 1) * 3 + i); *o++ = ' '; ncat(o, entry.y); *o = 0;
  static const uint8_t FX0[] = { 0, 3, 7 }, FN[] = { 2, 3, 4 };
  int16_t x = 64 - 11 * 10 / 2;                            // (11 letters, 10 pixels each at double size)
  for (uint8_t i = 0; b[i]; i++) ch(x + i * 10, 24, b[i], WHITE, 2);
  uint8_t ax = x + FX0[field] * 10 + FN[field] * 5 - 6;    // arrows above and below the part you're changing
  if (tick & 16) for (uint8_t k = 0; k < 4; k++) { ab.drawFastHLine(ax + 3 - k, 17 + k, 1 + 2 * k, WHITE); ab.drawFastHLine(ax + 3 - k, 44 - k, 1 + 2 * k, WHITE); }
  prompt();
  int8_t dv = repeat(UP_BUTTON) ? 1 : repeat(DOWN_BUTTON) ? -1 : 0;
  if (dv) {
    snd.tone(1200, 8);
    if (field == 0) entry.d = (entry.d + dv + monthDays(entry.m, entry.y) - 1) % monthDays(entry.m, entry.y) + 1;
    else if (field == 1) entry.m = (entry.m + dv + 11) % 12 + 1;
    else { uint16_t lo = asking ? 1946 : 2026, hi = !asking ? 2099 : sv.today.y < 2026 ? sv.today.y : 2026; entry.y = entry.y + dv < lo ? hi : entry.y + dv > hi ? lo : entry.y + dv; }   // (birthdays: 1946 to 2026, as far as his facts go)
    if (entry.d > monthDays(entry.m, entry.y)) entry.d = monthDays(entry.m, entry.y);
  }
  if (ab.justPressed(LEFT_BUTTON) && field) { field--; snd.tone(900, 8); }
  if (ab.justPressed(RIGHT_BUTTON) && field < 2) { field++; snd.tone(900, 8); }
  if (pressedB()) {
    snd.tone(200, 60);
    if (!asking) { sv.today = entry; sv.ok = 1; FX::saveGameState(sv); asking = 1; entry = Date{ 1, 1, 1990 }; field = 0; loadPage(two ? P_BIRTH1 : P_BIRTH); scr = ASK; }
    else if (before(sv.today, entry)) { loadPage(P_BADDATE); scr = ASK; }
    else if (two && asking == 1) { born = entry; asking = 2; entry = Date{ 1, 1, 1990 }; field = 0; loadPage(P_BIRTH2); scr = ASK; }
    else { randomSeed(micros()); if (two) { born2 = entry; matchFor(); } else { born = entry; readingFor(); } pi = 0; scr = READ; showPage(); }
  }
}
void row(uint8_t i, const char* label, const char* value) {   // one line of a card: the label on the left, its value set right
  font = 0; sayP(6, 14 + i * 8, label); say(122 - textW(value), 14 + i * 8, value, 99);   // (always the small font: whatever page came before)
}
void duo() {                                               // two of you: the four verdicts and the score, on one card
  centreP(4, PSTR("YOU TWO"));
  char b[16];
  static const char L0[] PROGMEM = "STAR SIGNS:", L1[] PROGMEM = "CHINESE ZODIAC:", L2[] PROGMEM = "ELEMENTS:", L3[] PROGMEM = "LIFE PATHS:";
  static const char* const L[] PROGMEM = { L0, L1, L2, L3 };
  for (uint8_t i = 0; i < 4; i++) { strcpy_P(b, (const char*)pgm_read_ptr(WORDS + vr[i])); row(i, (const char*)pgm_read_ptr(L + i), b); }
  char* o = b; ncat(o, pts > 99 ? 99 : pts); pcat(o, PSTR(" OUT OF 100")); *o = 0; row(5, PSTR("SCORE:"), b);
}
void summary() {                                           // the last page: all of it on one card
  centreP(4, PSTR("THAT'S YOU!"));
  char b[24]; char* o;
  o = b; ncat(o, born.d); *o++ = ' '; for (uint8_t i = 0; i < 3; i++) *o++ = pgm_read_byte(MON + (born.m - 1) * 3 + i); *o++ = ' '; ncat(o, born.y); *o = 0; row(0, PSTR("BORN:"), b);
  o = b; ncat(o, age); *o = 0; row(1, PSTR("AGE:"), b);
  strcpy_P(b, (const char*)pgm_read_ptr(SIGNNAMES + sgn)); row(2, PSTR("STAR SIGN:"), b);
  o = b; pcat(o, (const char*)pgm_read_ptr(ELEMNAMES + elem)); *o++ = ' '; pcat(o, (const char*)pgm_read_ptr(ANIMALNAMES + animal)); *o = 0; row(3, PSTR("CHINESE:"), b);
  o = b; ncat(o, pgm_read_byte(LIFEPATHS + lifeIdx)); *o = 0; row(4, PSTR("LIFE PATH:"), b);
  strcpy_P(b, (const char*)pgm_read_ptr(GENNAMES + gen)); row(5, PSTR("GENERATION:"), b);
}
void showPage() {                                          // start the page he's on
  countT = 0; uint16_t p = pages[pi];
  if (p < D_AGE) loadPage(p);
  else if (p == D_MWORD) loadPage(P_MWORD + vr[0] * 64 + vr[1] * 16 + vr[2] * 4 + vr[3]);   // (his last word: picked by all four verdicts)
  else if (p != D_SUM && p != D_DUO) { font = 0; dynPage(p); seeing = true; snd.tones(SEE); shown = 0; }
}
void reading() {
  if (countT < 255) countT++;
  uint16_t p = pages[pi];
  if (p == D_SUM || p == D_DUO) { if (p == D_SUM) summary(); else duo(); if (pressedB()) { pi++; showPage(); } return; }
  if (p == D_MSCORE && countT <= 241) {                  // the big reveal: it climbs with rising ticks, then a fanfare (or a groan)
    dynPage(p); shown = blen;
    if (countT < 240) { if (countT % 6 == 0) snd.tone(250 + level() * 8, 12); }
    else if (countT == 240) { if (pts >= 62) snd.tones(FANFARE); else snd.tone(300, 200, 150, 400); }
  }
  if (((p >= D_AGE && p <= D_MOON) && countT <= 61)) { dynPage(p); shown = blen; if (countT % 4 == 0 && countT < 60) snd.tone(1500 + countT * 20, 6); }   // (the numbers whirring up)
  if (p == D_MSCORE && countT < 240) { talk(); return; }   // (no skipping the reveal)
  talk(); if (talked()) prompt();
  if (!pi && ab.justPressed(A_BUTTON)) { scr = ENTER; asking = 1 + two; entry = two ? born2 : born; field = 0; return; }
  if (pressedB()) {
    if (!talked()) shown = blen;
    else if (++pi < nPages) showPage();
    else { scr = TITLE; snd.tone(300, 60); }
  }
}
void title() {
  drawOracle(); inset();
  FX::drawBitmap(55, 7, FX_TITLE, 0, dbmNormal);           // PAST FUTURE: old-style Past, cyber FUTURE (63 wide, centred on 86)
  static bool tune; if (!tune) { snd.tones(TUNE); tune = true; }
  if (ab.justPressed(LEFT_BUTTON) || ab.justPressed(RIGHT_BUTTON)) { two = ab.justPressed(RIGHT_BUTTON); snd.tone(900, 8); }
  for (uint8_t k = 0; k < 2; k++) {                        // ME or US, in small pixel letters: the one you're on in a box
    uint8_t x = k ? 92 : 66;
    if (k == two) ab.fillRoundRect(x - 3, 49, 20, 10, 2, WHITE);
    FX::drawBitmap(x, 51, FX_MEUS, k, k == two ? dbmReverse : dbmNormal);
  }
  if (pressedB()) { tune = false; snd.tone(200, 80); asking = 0; field = 0; hello = 1; entry = sv.today; loadPage(two ? P_HELLO2 : P_HELLO); scr = ASK; }
}
void ask() {                                               // he speaks, then you tell him a date
  talk(); if (talked()) prompt();
  if (backable() && ab.justPressed(A_BUTTON)) { scr = ENTER; asking = 1; entry = born; field = 0; }
  if (hello) {                                             // (the first thing he says: up or down turns the sound on or off, remembered)
    if (ab.justPressed(UP_BUTTON) || ab.justPressed(DOWN_BUTTON)) { ab.audio.toggle(); ab.audio.saveOnOff(); snd.tone(300, 50, 400, 80); }
    for (uint8_t k = 0; k < 3; k++) { ab.drawFastHLine(58 - k, 45 + k, 1 + 2 * k, WHITE); ab.drawFastHLine(58 - k, 56 - k, 1 + 2 * k, WHITE); }   // (up and down arrows)
    sayP(64, 48, ab.audio.enabled() ? PSTR("SOUND ON") : PSTR("SOUND OFF"));
  }
  if (pressedB()) { if (!talked()) shown = blen; else if (hello) { hello = 0; loadPage(P_TODAY); } else scr = ENTER; }
}

void setup() {
  ab.boot(); ab.display(); FX::begin(FX_DATA_PAGE, FX_SAVE_PAGE); ab.flashlight(); ab.systemButtons(); ab.audio.begin(); ab.waitNoButtons();
  ab.setFrameRate(60);
  if (!FX::loadGameState(sv) || !sv.ok) sv = Save{ { 20, 11, 2026 }, 0 };   // (until you tell him: the day this game came out)
}
void loop() {
  if (!ab.nextFrame()) return;
  ab.pollButtons(); tick++;
  if (scr == TITLE) title(); else if (scr == ASK) ask(); else if (scr == ENTER) enterScreen(); else reading();
  ab.drawRoundRect(1, 1, WIDTH - 2, HEIGHT - 2, 5, WHITE); ab.drawRoundRect(2, 2, WIDTH - 4, HEIGHT - 4, 4, WHITE);   // a thick round-cornered border, a white rim outside it
  for (uint16_t i = 0; i < WIDTH * HEIGHT / 8; i++) ab.sBuffer[i] ^= 0xFF;   // a white screen: everything is drawn white on black, then flipped
  FX::display(CLEAR_BUFFER);
}
