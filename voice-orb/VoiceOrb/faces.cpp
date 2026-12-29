#pragma GCC optimize("O2")
#include "faces.h"

#include <math.h>
#include <string.h>

#include "ui.h"

namespace ui {

static constexpr float TAU = 6.2831853f;
static uint32_t pack(float r, float g, float b) {
  auto k = [](float v) { return v < 0 ? 0u : v > 255 ? 255u : (uint32_t)v; };
  return k(r) << 20 | k(g) << 10 | k(b);
}
static float smooth(float a, float b, float x) { x = (x - a) / (b - a); x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }

// ---- The red eye ---------------------------------------------------------------------------
enum : uint8_t { Plain, Metal, Glass, Sweep };

void Eye::frame(Mode m, float level, float dt) {
  if (!ready_) {                                // what never changes: the metal ring and the reflections
    ready_ = true;
    for (int i = 0; i < FAR; i++) {
      const float r = i / 4.0f;
      float metal = smooth(103, 104.5f, r) * (1 - smooth(116, 117.5f, r));
      metal *= .45f + .55f * expf(-(r - 112) * (r - 112) / 14);               // a rounded edge
      const float glass = smooth(68, 71, r) * (1 - smooth(78, 82, r)) + .55f * smooth(88, 90, r) * (1 - smooth(92, 95, r));
      band_[i] = metal > 0 ? Metal : glass > 0 ? Glass : r > 38 && r < 58 ? Sweep : Plain;
      much_[i] = (uint8_t)(255 * (metal > 0 ? metal : glass));
    }
    for (int a = 0; a < 1024; a++) {
      const float q = a / 1024.0f;              // 0 right, .25 bottom, .75 top
      auto near = [q](float at, float w) { float d = fabsf(q - at); if (d > .5f) d = 1 - d; return expf(-d * d / (w * w)); };
      auto pane = [q](float from, float to) { return smooth(from, from + .012f, q) * (1 - smooth(to - .012f, to, q)); };
      around_[Metal][a] = (uint8_t)(255 * fminf(1, .20f + .75f * near(.66f, .09f) + .35f * near(.90f, .05f) + .50f * near(.17f, .08f) + .15f * near(.42f, .05f)));
      around_[Glass][a] = (uint8_t)(255 * fminf(1, .85f * pane(.63f, .715f) + .60f * pane(.735f, .80f) + .28f * pane(.86f, .90f) + .22f * pane(.15f, .24f)));
    }
    for (int i = 0; i < 513; i++) exp_[i] = i < 512 ? expf(-i / 64.0f) : 0;
    for (int i = 0; i < FAR; i++) {
      const float r = i / 4.0f;
      edge_[i] = 1 - smooth(92, 102, r);
      hotAt_[i] = powf(r, 1.7f);
      dotAt_[i] = powf(r, 2.6f);
      deep_[i] = expf(-r * r / (56 * 56)) * edge_[i];
      line_[i] = expf(-(r - 62) * (r - 62) / 1.6f) * .16f + expf(-(r - 98) * (r - 98) / 2.0f) * .10f;
    }
    for (int i = 0; i < 256; i++) {
      tint_[Metal][i] = pack(i * .80f, i * .83f, i * .90f);
      tint_[Glass][i] = pack(i * .50f, i * .30f, i * .30f);
      tint_[Sweep][i] = pack(i * .95f, i * .22f, i * .10f);
    }
  }
  struct To { float power, wide, pupil, sweep, ear; } to;
  switch (m) {
    case Mode::Waiting:   to = {.85f, 27, 6.0f, 0, .35f}; break;
    case Mode::Listening: to = {.95f, 29, 6.5f, 0, 1}; break;
    case Mode::Thinking:  to = {.70f, 21, 4.0f, 1, 0}; break;
    case Mode::Speaking:  to = {.80f, 26, 6.0f, 0, 0}; break;
    case Mode::Trouble:   to = {.30f, 20, 2.5f, 0, 0}; break;
    default:              to = {.62f, 25, 5.0f, 0, 0};
  }
  const float k = 1 - expf(-dt * 5);
  power_ += (to.power - power_) * k; wide_ += (to.wide - wide_) * k; pupil_ += (to.pupil - pupil_) * k;
  sweep_ += (to.sweep - sweep_) * k; ear_ += (to.ear - ear_) * k;
  t_ = fmodf(t_ + dt, 1000);
  turn_ = fmodf(turn_ + dt * .55f, 1);

  float power = power_ + .05f * sinf(t_ * 1.4f), wide = wide_, pupil = pupil_;
  if (m == Mode::Speaking) { power += level * .55f; wide += level * 17; pupil += level * 4; }
  if (m == Mode::Listening) { power += level * .15f; pupil += level * 2; }
  if (m == Mode::Trouble) {                     // a failing lamp
    const float f = sinf(t_ * 13) + sinf(t_ * 7.3f) + sinf(t_ * 2.1f);
    if (f > 1.5f) power *= .45f;
  }
  const float ringAt = 48 + level * ear_ * 5;
  auto fall = [this](float x) {                 // e to the power of -x
    x *= 64;
    if (x >= 511) return 0.0f;
    const int i = (int)x;
    return exp_[i] + (exp_[i + 1] - exp_[i]) * (x - i);
  };
  const float hotBy = powf(wide, -1.7f), dotBy = powf(pupil, -2.6f), haloBy = 1 / (pupil * 1.7f), dotUp = fminf(1, power * 1.25f);
  for (int i = 0; i < FAR; i++) {
    const float r = i / 4.0f, deep = deep_[i] * power, line = line_[i] * (.4f + power);
    const float hot = fall(hotAt_[i] * hotBy) * power, dot = fall(dotAt_[i] * dotBy) * dotUp, halo = fall(r * haloBy) * power;
    base_[i] = pack(235 * hot + 95 * deep + 255 * dot + 90 * halo + 150 * line + 7 * edge_[i], 14 * hot + 215 * dot + 70 * halo + 14 * line, 8 * hot + 4 * deep + 110 * dot + 12 * halo + 12 * line);
    if (band_[i] == Sweep) much_[i] = (uint8_t)(255 * fall((r - ringAt) * (r - ringAt) / 5));
  }
  for (int a = 0; a < 1024; a++) {              // thinking: a light goes round. Listening: a ring that hears you
    float d = turn_ - a / 1024.0f;
    d -= floorf(d);
    const float v = sweep_ * (d < .45f ? (1 - d / .45f) * (1 - d / .45f) : 0) + ear_ * (.16f + .84f * level);
    around_[Sweep][a] = (uint8_t)(255 * fminf(1, v));
  }
}

void Eye::row(int dy, const uint32_t *lut, int half, uint32_t *acc) const {
  const float in = (float)(REACH * REACH) - (dy + .5f) * (dy + .5f);
  if (in <= 0) return;
  const int n = (int)sqrtf(in);
  lut += half - n; acc += half - n;
  for (int i = 0; i < n * 2; i++) {
    const uint32_t p = lut[i];
    const int r = p >> 16;
    if (r >= FAR) continue;
    uint32_t s = base_[r];
    if (const int b = band_[r]) s += tint_[b][much_[r] * around_[b][p & 1023] >> 8];
    acc[i] = s;
  }
}

// ---- The pixel pet -------------------------------------------------------------------------
// A small mint fox with an orb on its collar. Letters are colours, see frame(). The first
// sprites are left halves, mirrored around the middle.
static const char *const HEAD[] = {
    "......KKKKKKK",
    "....KKLLLLLLL",
    "...KLLLBBBBBB",
    "..KLLBBBBBBBB",
    ".KLLBBBBBBBBB",
    ".KLBBBBBBBBBB",
    "KLBBBBBBBBBBB",
    "KBBBBBBBBBBBB",
    "KBBBBBBBBBBBB",
    "KBBBBBBBBBBWW",
    "KWBBBBBBBWWWW",
    ".KWWWBBWWWWWW",
    ".KWWWWWWWWWWW",
    "..KKWWWWWWWWW",
    "....KKKKKKKKK"};
static const char *const BODY[] = {
    "......KBBBBBB",
    ".....KBBBWWWW",
    ".....KBBWWWWW",
    "....KBBBWWWWW",
    "....KBBBWWWWW",
    "....KBBBWWWWW",
    "....KDBBBWWWW",
    "....KNNNNKDDD",
    "....KNNNNKKKK",
    ".....KKKK...."};
static const char *const EAR_UP[] = {
    "..KK......",
    ".KNNK.....",
    ".KNNNK....",
    ".KBNNNK...",
    ".KBPBBBK..",
    ".KBPPBBBK.",
    ".KBPPPBBBK",
    ".KBPPPPBBB",
    "..KBPPPBBB",
    "..KBBPPBBB"};
static const char *const EAR_LOW[] = {
    "KKKK......",
    "KNNNKKK...",
    ".KNNBBBKKK",
    ".KNBPPBBBB",
    "..KBBPPPBB",
    "...KKBBPBB",
    ".....KKBBB"};
static const char *const TAIL[] = {
    "...KKK..",
    "..KWWWK.",
    ".KWWWWWK",
    ".KWWWWBK",
    ".KWWBBBK",
    ".KBBBBBK",
    "KBBBBBK.",
    "BBBBBDK.",
    "BBBBDK..",
    "DDDKK..."};
static const char *const EYE_OPEN[] = {".EE.", "EHHE", "EHEE", "EEEE", "EEVE", ".EE."};
static const char *const EYE_SHUT[] = {"....", "....", "....", "E..E", ".EE.", "...."};
static const char *const EYE_GLAD[] = {"....", "....", ".EE.", "E..E", "E..E", "...."};
static const char *const EYE_SAD[] = {"....", "EE..", ".EEE", "EHEE", "EEEE", ".EE."};
static const char *const MOUTH[][4] = {
    {"..EE..", "E.EE.E", ".E..E.", "......"},      // a small smile under the nose
    {"..EE..", "..EE..", ".ERRE.", "..EE.."},
    {"..EE..", ".ERRE.", ".ERRE.", "..EE.."},
    {".EEEE.", "ERRRRE", "ERTTRE", ".EEEE."},
    {"..EE..", "......", "..EE..", ".E..E."}};
static const char *const PAW[] = {".KKK", "KNNK", "KNNK", ".KK."};
static const char *const SLEEP[] = {"GGGG", "..G.", ".G..", "GGGG"};
static const char *const DROP[] = {".U.", "UUU", "UHU", ".U."};

void Pet::dot(int x, int y, char c) { if (c != '.' && x >= 0 && y >= 0 && x < GW && y < GH) cell_[y][x] = ink_[c & 127]; }
void Pet::whole(const char *const *rows, int n, int x, int y, bool flip) {
  for (int r = 0; r < n; r++) { const int w = strlen(rows[r]); for (int i = 0; i < w; i++) dot(x + i, y + r, rows[r][flip ? w - 1 - i : i]); }
}
void Pet::half(const char *const *rows, int n, int y) {
  for (int r = 0; r < n; r++) { const int w = strlen(rows[r]); for (int i = 0; i < w; i++) { dot(GW / 2 - w + i, y + r, rows[r][i]); dot(GW / 2 + w - 1 - i, y + r, rows[r][i]); } }
}
#define ROWS(a) a, (int)(sizeof(a) / sizeof(a[0]))

void Pet::frame(Mode m, float level, Rgb glow, float dt) {
  if ((int)m != last_) { last_ = (int)m; since_ = 0; blink_ = fminf(blink_, 1.5f); }
  t_ = fmodf(t_ + dt, 1000);
  since_ += dt;
  asleep_ = m == Mode::Idle && since_ > 20;
  if ((blink_ -= dt) < -.13f) blink_ = 1.5f + 3.5f * chance();
  if ((glance_ -= dt) < 0) { look_ = look_ ? 0 : chance() < .5f ? -1 : 1; glance_ = look_ ? .9f : 2.5f + 4 * chance(); }
  if ((twitch_ -= dt) < -.22f) twitch_ = 3 + 6 * chance();
  mouth_ += (level - mouth_) * (1 - expf(-dt * 25));

  const float beat = .5f + .5f * sinf(t_ * (m == Mode::Thinking ? 6 : asleep_ ? 1.2f : 2.4f));
  const float lit = asleep_ ? .35f + .15f * beat : fminf(1.2f, .65f + .3f * beat + level * .5f);
  auto ink = [this](char c, float r, float g, float b) { ink_[(int)c] = pack(r, g, b); };
  ink('K', 22, 74, 92);    ink('L', 150, 240, 212); ink('B', 88, 208, 184);  ink('D', 48, 150, 150);
  ink('W', 255, 244, 222); ink('P', 255, 160, 160); ink('N', 58, 70, 140);   ink('E', 26, 26, 52);
  ink('H', 255, 255, 255); ink('V', 96, 110, 190);  ink('R', 200, 60, 80);   ink('T', 255, 140, 140);
  ink('C', 255, 150, 140); ink('G', 120, 140, 190); ink('U', 110, 190, 255); ink('Y', 236, 180, 70);
  ink('O', glow.r * lit + 60 * lit, glow.g * lit + 60 * lit, glow.b * lit + 60 * lit);
  ink('o', glow.r * lit * .75f, glow.g * lit * .75f, glow.b * lit * .75f);
  ink('S', glow.r, glow.g, glow.b);
  ink('s', glow.r * .5f, glow.g * .5f, glow.b * .5f);
  memset(cell_, 0, sizeof cell_);

  // Where the parts are. Everything moves by whole pixels.
  const float pace = asleep_ ? .9f : m == Mode::Speaking ? 5 : m == Mode::Listening ? 0 : 1.9f;
  const int breath = sinf(t_ * pace) > .2f;
  const bool sad = m == Mode::Trouble;
  int head = 9 + (sad || asleep_ ? 2 : 0) + breath, lean = 0;
  if (m == Mode::Speaking && mouth_ > .45f) head--;
  if (m == Mode::Thinking) lean = 1;
  const int body = 23;

  const int wag = m == Mode::Speaking || m == Mode::Waiting ? (int)(t_ * 5) & 1 : asleep_ || sad ? 0 : sinf(t_ * 1.3f) > .6f;
  whole(ROWS(TAIL), 27 + wag, asleep_ || sad ? 23 : 21 - wag);
  half(ROWS(BODY), body);
  if (m != Mode::Thinking) { whole(ROWS(PAW), 15, body + 4); whole(ROWS(PAW), 21, body + 4, true); }

  // Ears: up when it hears something, down when it is sad or asleep.
  const int perk = m == Mode::Listening ? 1 : 0;
  if (sad || asleep_) { whole(ROWS(EAR_LOW), 3, head + 1); whole(ROWS(EAR_LOW), 27, head + 1, true); }
  else {
    const bool flick = twitch_ < 0 && m != Mode::Listening;
    whole(ROWS(EAR_UP), 7 - (flick ? 1 : 0) + lean, head - 7 - perk + (flick ? 1 : 0));
    whole(ROWS(EAR_UP), 23 + lean, head - 7 - perk, true);
  }
  for (int r = 0; r < 15; r++) for (int i = 0; i < 13; i++) { dot(7 + i + lean, head + r, HEAD[r][i]); dot(32 - i + lean, head + r, HEAD[r][i]); }

  // The face.
  const int fx = lean + (m == Mode::Idle && !asleep_ ? look_ : 0), ey = head + 5 - (m == Mode::Thinking ? 1 : 0);
  const bool shut = asleep_ || (blink_ < 0 && !sad), glad = m == Mode::Speaking && fmodf(since_, 5) > 3.6f;
  if (sad) { whole(ROWS(EYE_SAD), 11 + fx, ey, true); whole(ROWS(EYE_SAD), 25 + fx, ey); }
  else for (int x : {11, 25}) {
    if (shut) whole(ROWS(EYE_SHUT), x + fx, ey);
    else if (glad) whole(ROWS(EYE_GLAD), x + fx, ey);
    else whole(ROWS(EYE_OPEN), x + fx, ey);
  }
  for (int x : {9, 10, 29, 30}) dot(x + lean, head + 11, 'C');
  for (int x : {8, 9, 10, 29, 30, 31}) dot(x + lean, head + 10, 'C');
  const int say = sad ? 4 : m != Mode::Speaking ? 0 : mouth_ < .12f ? 0 : mouth_ < .3f ? 1 : mouth_ < .55f ? 2 : 3;
  whole(ROWS(MOUTH[say]), 17 + fx, head + 10);

  // The collar, and the orb on it.
  for (int x = 14; x < 26; x++) dot(x + (lean ? 0 : 0), head + 15, 'Y');
  static const char *const ORB[] = {".OO.", "OHOO", "OOOo", ".oo."};
  whole(ROWS(ORB), 18, head + 15);

  if (m == Mode::Thinking) {                    // a paw at its chin, and dots that come and go
    whole(ROWS(PAW), 15, body + 4);
    whole(ROWS(PAW), 22, body - 1, true);
    const int n = (int)(since_ * 2.5f) % 4;
    for (int i = 0; i < n; i++) for (int k = 0; k < 4; k++) dot(34 + i * 2 + (k & 1), 7 - i * 3 + (k >> 1) + 1, 'S');
  }
  if (m == Mode::Listening) {                   // the louder, the more waves reach its ears
    const int n = level < .06f ? 0 : level < .3f ? 1 : level < .6f ? 2 : 3;
    for (int i = 0; i < n; i++) for (int k = -1 - i; k <= 1 + i; k++) {
      const int in = k == -1 - i || k == 1 + i;
      dot(5 - i * 2 + in, 15 + k, i == n - 1 ? 's' : 'S'); dot(34 + i * 2 - in, 15 + k, i == n - 1 ? 's' : 'S');
    }
  }
  if (asleep_) {
    const float p = fmodf(t_ * .35f, 1);
    if (p < .85f) whole(ROWS(SLEEP), 30 + (int)(p * 5), 9 - (int)(p * 8));
  }
  if (sad) { const float p = fmodf(t_ * .6f, 1.6f); if (p < 1) whole(ROWS(DROP), 32, head + 1 + (int)(p * 5)); }
}

void Pet::row(int y, uint32_t *acc) const {
  if (y < 0 || y >= TALL) return;
  const uint32_t *c = cell_[y / PX];
  for (int x = 0; x < GW; x++) if (c[x]) for (int k = 0; k < PX; k++) acc[x * PX + k] = c[x];
}

uint32_t Pet::key(int y0, int rows) const {
  uint32_t h = 2166136261u;
  for (int c = (y0 < 0 ? 0 : y0) / PX; c < GH && c * PX < y0 + rows; c++) for (uint32_t v : cell_[c]) { h = (h ^ v) * 16777619u; h ^= h >> 15; }
  return h ? h : 1;
}

}  // namespace ui
