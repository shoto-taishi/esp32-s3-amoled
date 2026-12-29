#pragma GCC optimize("O2")
#include "ui.h"

#include <math.h>
#include <string.h>

#include "font_han.h"

namespace ui {

static constexpr int CX = W / 2, CY = 172;
static constexpr float TAU = 6.2831853f;

static uint32_t decode(const std::string &s, size_t &i) {
  const uint8_t c = s[i++];
  if (c < 0x80) return c;
  int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
  uint32_t v = n == 3 ? c & 7 : n == 2 ? c & 15 : c & 31;
  while (n-- && i < s.size()) v = v << 6 | (s[i++] & 63);
  return v;
}
static const Glyph *find(const Font &f, uint32_t c) {
  int a = 0, b = f.count - 1;
  while (a <= b) {
    const int m = (a + b) / 2;
    if (f.glyphs[m].code == c) return &f.glyphs[m];
    if (f.glyphs[m].code < c) a = m + 1; else b = m - 1;
  }
  return nullptr;
}
// Noto's Chinese next to Inter's Latin, on one baseline.
static bool wide(uint32_t c) { return c >= 0x2E80 && c < 0xFFE7; }
static const Glyph *find(const Font &f, uint32_t c, const Font *&from) {
  from = &f;
  if (const Glyph *g = find(f, c)) return g;
  from = &FONT_HAN;
  if (c > 0xFFFF) {
    uint32_t k = 0;
    for (; k < sizeof HAN_HIGH / 4 && HAN_HIGH[k] != c; k++) {}
    c = k < sizeof HAN_HIGH / 4 ? 0xE000 + k : 0x25A1;
  }
  const Glyph *g = find(FONT_HAN, c);
  return g || !wide(c) || (c >= 0xAC00 && c < 0xD7B0) ? g : find(FONT_HAN, 0x25A1);   // a box for a rare character
}
static bool among(uint32_t c, const char32_t *set) {
  while (*set && *set != c) set++;
  return *set;
}
static bool noStart(uint32_t c) { return among(c, U"，。、！？；：）」』】》〉”’…—·ー％,.!?;:)%"); }
static bool noEnd(uint32_t c) { return among(c, U"（「『【《〈“‘(#$"); }
static bool hasWide(const std::string &s) {
  for (size_t i = 0; i < s.size();) if (wide(decode(s, i))) return true;
  return false;
}
bool canDraw(const std::string &s) {
  int have = 0, miss = 0;
  for (size_t i = 0; i < s.size();) { const Font *f; (find(FONT_BIG, decode(s, i), f) ? have : miss)++; }
  return miss * 5 <= have;
}

void Screen::begin(uint32_t *lut) {
  lut_ = lut;
  for (int y = 0; y < BOX; y++)
    for (int x = 0; x < BOX; x++) {
      const float dx = x - BOX / 2 + .5f, dy = y - BOX / 2 + .5f;
      const float a = atan2f(dy, dx) / TAU + 1;
      const uint32_t r = (uint32_t)(sqrtf(dx * dx + dy * dy) * 4 + .5f);     // quarter pixels
      lut_[y * BOX + x] = r << 16 | ((uint32_t)(a * 1024) & 1023);
    }
  for (int i = 0; i < 1024; i++) {              // brightness by distance from a ring
    const float d = (i - 512) / 4.0f;
    body_[i] = fmaxf(0, d < 0 ? .07f + .55f * expf(d / 17) : .62f * expf(-d / 8) - .006f);
    rim_[i] = .5f * expf(-d * d / 3);
  }
  now_ = look(Mode::Idle);
}

Screen::Look Screen::look(Mode m) {
  switch (m) {
    case Mode::Waiting:   return {{{0, 175, 130}, {20, 100, 205}, {90, 205, 165}}, 80, 4, .8f, 30};
    case Mode::Listening: return {{{0, 215, 150}, {30, 120, 255}, {120, 255, 190}}, 88, 6, 1.6f, 30};
    case Mode::Thinking:  return {{{255, 160, 40}, {215, 70, 30}, {120, 70, 220}}, 74, 9, 3.2f, 0};
    case Mode::Speaking:  return {{{255, 95, 80}, {255, 170, 60}, {165, 60, 225}}, 86, 6, 1.4f, 30};
    case Mode::Trouble:   return {{{170, 25, 25}, {110, 15, 30}, {80, 20, 20}}, 70, 3, .5f, 0};
    default:              return {{{20, 80, 200}, {0, 130, 150}, {70, 50, 180}}, 78, 4, .6f, 0};
  }
}

int Screen::layout(const std::string &s, const Font &f, int top, int maxLines, uint8_t alpha, bool draw, int step) {
  struct Line { size_t a, b; int w; };
  std::vector<Line> lines;
  constexpr int MAXW = W - 36;
  size_t start = 0, i = 0, brk = 0, next = 0;   // a line may end at brk, and the one after starts at next
  uint32_t before = 0;
  int w = 0, brkW = 0;
  while (i < s.size()) {
    const size_t at = i;
    const uint32_t c = decode(s, i);
    const Font *from;
    const Glyph *g = find(f, c, from);
    if (c == '\n') { lines.push_back({start, at, w}); start = i; w = 0; brk = 0; before = 0; continue; }
    if (c == ' ') { brk = at; next = i; brkW = w; }
    else if (at > start && before != ' ' && (wide(c) || wide(before)) && !noStart(c) && !noEnd(before)) { brk = next = at; brkW = w; }
    before = c;
    const int adv = g ? g->advance : 0;
    if (w + adv > MAXW && at > start) {
      if (brk > start) { lines.push_back({start, brk, brkW}); i = next; }
      else { lines.push_back({start, at, w}); i = at; }
      start = i; w = 0; brk = 0; before = 0;
      continue;
    }
    w += adv;
  }
  if (start < s.size()) lines.push_back({start, s.size(), w});
  if (!step) step = f.line;
  if (!draw) return (int)lines.size();
  int y = top + f.ascent;
  for (int n = 0; n < (int)lines.size() && n < maxLines; n++, y += step) {
    int x = (W - lines[n].w) / 2;
    for (size_t k = lines[n].a; k < lines[n].b;) {
      const Font *from;
      const Glyph *g = find(f, decode(s, k), from);
      if (!g) continue;
      if (g->w) text_.push_back({x + g->x, y + g->y, from, g, alpha});
      x += g->advance;
    }
  }
  return (int)lines.size();
}

void Screen::frame(const View &v, float dt) {
  if (dt > .1f) dt = .1f;
  if (v.caption != caption_) { caption_ = v.caption; fade_ = 0; }
  fade_ = fminf(1, fade_ + dt * 5);
  v_ = v;

  const Look to = look(v.mode);
  const float k = 1 - expf(-dt * 6);
  auto ease = [k](float &a, float b) { a += (b - a) * k; };
  for (int i = 0; i < 3; i++) { ease(now_.c[i].r, to.c[i].r); ease(now_.c[i].g, to.c[i].g); ease(now_.c[i].b, to.c[i].b); }
  ease(now_.radius, to.radius); ease(now_.wobble, to.wobble); ease(now_.speed, to.speed); ease(now_.react, to.react);
  level_ += (v.level - level_) * (1 - expf(-dt * (v.level > level_ ? 30 : 9)));
  t_ += dt * now_.speed;

  // Three wobbling rings; each has its own shape, and loudness pushes them apart.
  if (v.mode != Mode::Setup) {
    float top = 0;
    for (int l = 0; l < 3; l++) {
      const float ph = l * 2.1f, amp = now_.wobble + level_ * now_.react * .45f;
      const float base = now_.radius - l * 5 + level_ * now_.react * (1 - l * .25f) + 2.5f * sinf(t_ * 1.3f + ph);
      for (int a = 0; a < 1024; a++) {
        const float q = a * TAU / 1024;
        const float r = base + amp * (.55f * sinf(2 * q + t_ * (1.1f + l * .3f) + ph) +
                                      .35f * sinf(3 * q - t_ * (1.7f - l * .4f) + ph * 2) +
                                      .20f * sinf(5 * q + t_ * 2.3f + ph * 3));
        radius_[l][a] = (int16_t)(r * 4);
        if (r > top) top = r;
      }
      const Rgb c = now_.c[l];
      for (int i = 0; i < 1024; i++) {
        const float g = body_[i], rim = rim_[i];
        auto ch = [&](float v) { const float o = v * g + (v * .4f + 150) * rim; return (uint32_t)(o > 255 ? 255 : o); };
        glow_[l][i] = ch(c.r) << 20 | ch(c.g) << 10 | ch(c.b);
      }
    }
    reach_ = fminf(top + 37, BOX / 2 - 1);
  }

  // The charge ring fades in, and fills up from empty as it appears.
  ring_ += ((v.ring && v.battery >= 0 ? 1 : 0) - ring_) * (1 - expf(-dt * 4));
  if (ring_ < .02f && !v.ring) ring_ = fill_ = 0;
  fill_ += (v.battery / 100.0f - fill_) * (1 - expf(-dt * 2));
  if (v.battery / 100.0f - fill_ < .01f && v.battery >= 100) fill_ = 1;
  text_.clear();
  const uint8_t alpha = (uint8_t)(fade_ * 255);
  if (v.mode == Mode::Setup) {
    layout(v.caption, FONT_BIG, 296, 3, alpha, true);
  } else if (!v.caption.empty() && canDraw(v.caption)) {
    const int n = layout(v.caption, FONT_BIG, 0, 99, 0, false);
    if (n <= 3) layout(v.caption, FONT_BIG, 311 + (3 - n) * 12, 3, alpha, true);
    else if (hasWide(v.caption)) layout(v.caption, FONT_BIG, 306, 4, alpha, true, 29);   // Chinese has one size
    else layout(v.caption, FONT_SMALL, 306, 4, alpha, true);
  }
  if (!v.note.empty()) {
    const int n = layout(v.note, FONT_SMALL, 0, 99, 0, false);
    layout(v.note, FONT_SMALL, 438 - n * FONT_SMALL.line, 3, 150, true);
  }
  if (showsBattery()) {                         // clear of the rounded corner and the volume bar
    const std::string s = std::to_string(v.battery) + "%";
    int w = 0;
    for (char c : s) w += find(FONT_SMALL, c)->advance;
    batteryX_ = W - 46 - w;
    for (char c : s) {
      const Glyph *g = find(FONT_SMALL, c);
      text_.push_back({batteryX_ + g->x, 44 + g->y, &FONT_SMALL, g, 170});
      batteryX_ += g->advance;
    }
    batteryX_ += -w - 31 - (v.charging ? 13 : 0);                       // the little battery goes left of the number
  }
}

void Screen::orbRow(int y, uint32_t *acc) const {
  const int ly = y - (CY - BOX / 2);
  const float dy = y - CY + .5f, in = reach_ * reach_ - dy * dy;
  if (ly < 0 || ly >= BOX || in <= 0) return;
  const int half = (int)sqrtf(in);
  const uint32_t *lut = lut_ + ly * BOX + BOX / 2 - half;
  uint32_t *o = acc + CX - half;
  for (int n = half * 2; n--;) {
    const uint32_t p = *lut++;
    const int r = p >> 16, a = p & 1023;
    uint32_t s = 0;
    for (int l = 0; l < 3; l++) {
      int d = r - radius_[l][a] + 512;
      d = d < 0 ? 0 : d > 1023 ? 1023 : d;
      s += glow_[l][d];                         // 10 bits a channel leaves room for the sum
    }
    *o++ = s;
  }
}

void Screen::ringRow(int y, uint32_t *acc) const {
  constexpr int OUTER = 136 * 4, INNER = 131 * 4;
  const int ly = y - (CY - BOX / 2);
  const float dy = y - CY + .5f, out = OUTER / 4.0f * (OUTER / 4.0f) - dy * dy, in = INNER / 4.0f * (INNER / 4.0f) - dy * dy;
  if (ly < 0 || ly >= BOX || out <= 0) return;
  const int far = (int)sqrtf(out) + 1, near = in > 0 ? (int)sqrtf(in) - 1 : 0;
  const Rgb c = v_.full ? Rgb{60, 220, 140} : now_.c[1];
  const float glint = v_.charging ? fmodf(t_ * .55f, 1.25f) * fill_ : -1;    // light runs along the filled part
  const uint32_t *lut = lut_ + ly * BOX;
  for (int side = 0; side < 2; side++)
    for (int k = near; k < far; k++) {
      const int x = side ? BOX / 2 + k : BOX / 2 - 1 - k;
      if (x < 0 || x >= BOX) continue;
      const uint32_t p = lut[x];
      const int r = p >> 16;
      if (r < INNER || r > OUTER) continue;
      const float edge = fminf(1, fminf(r - INNER, OUTER - r) / 5.0f);
      const float at = (((p & 1023) + 256) & 1023) / 1024.0f;                 // clockwise from the top
      float light = at <= fill_ ? .75f : .13f, white = 0;
      if (glint >= 0 && at <= fill_) { const float d = glint - at; if (d >= 0 && d < .12f) white = 150 * (1 - d / .12f); }
      auto ch = [&](float q) { const float o = (q * light + (at <= fill_ ? 30 : 12) + white) * edge * ring_; return (uint32_t)(o > 255 ? 255 : o); };
      acc[CX - BOX / 2 + x] += ch(c.r) << 20 | ch(c.g) << 10 | ch(c.b);
    }
}

void Screen::strip(int y0, int rows, uint16_t *out) const {
  static const uint8_t DITHER[4] = {0, 5, 7, 2};
  uint32_t acc[W];
  for (int y = y0; y < y0 + rows; y++) {
    uint16_t *line = out + (y - y0) * W;
    if (v_.mode == Mode::Setup) {
      memset(line, 0, W * 2);
      if (v_.codeSize) {
        const int m = 252 / (v_.codeSize + 6), side = m * (v_.codeSize + 6);
        const int x0 = (W - side) / 2, yy = y - 24;
        if (yy >= 0 && yy < side)
          for (int x = 0; x < side; x++) {
            const int qx = x / m - 3, qy = yy / m - 3;
            const bool dark = qx >= 0 && qy >= 0 && qx < v_.codeSize && qy < v_.codeSize && v_.code[qy * v_.codeSize + qx];
            line[x0 + x] = dark ? 0 : 0xFFFF;
          }
      }
    } else {
      memset(acc, 0, sizeof acc);
      orbRow(y, acc);
      if (ring_ > 0) ringRow(y, acc);
      for (int x = 0; x < W; x++) {
        const uint32_t s = acc[x];
        if (!s) { line[x] = 0; continue; }
        const uint32_t dt = DITHER[(x & 1) | (y & 1) << 1];
        uint32_t r = (s >> 20) + dt, g = (s >> 10 & 1023) + (dt >> 1), b = (s & 1023) + dt;
        if (r > 255) r = 255;
        if (g > 255) g = 255;
        if (b > 255) b = 255;
        line[x] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
      }
    }
    if (showsBattery() && y >= 32 && y < 44) {   // 22 x 12 with a tip, filled in the orb's own colour
      const int r = y - 32, fill = (v_.battery * 18 + 99) / 100;
      Rgb c = v_.battery <= 15 && !v_.charging ? Rgb{255, 80, 60} : v_.full ? Rgb{60, 220, 140} : now_.c[0];
      const float up = 90 + (v_.charging ? 50 * sinf(t_ * 3) : 0);        // breathes while it charges
      auto put = [&](int x, float R, float G, float B) {
        auto k = [](float v) { return v < 0 ? 0u : v > 255 ? 255u : (uint32_t)v; };
        line[batteryX_ + x] = (uint16_t)(k(R) >> 3 << 11 | k(G) >> 2 << 5 | k(B) >> 3);
      };
      for (int x = 0; x < 22; x++) {
        const bool edgeX = x == 0 || x == 21, edgeY = r == 0 || r == 11;
        if (edgeX && edgeY) continue;           // rounded
        if (edgeX || edgeY) put(x, 150, 150, 150);
        else if (x >= 2 && x < 2 + fill && r >= 2 && r < 10) put(x, c.r * .7f + up, c.g * .7f + up, c.b * .7f + up);
      }
      static const uint8_t BOLT[12] = {0x04, 0x0C, 0x0C, 0x18, 0x38, 0x7F, 0xFE, 0x1C, 0x18, 0x30, 0x30, 0x20};
      if (v_.charging) for (int x = 0; x < 8; x++) if (BOLT[r] >> (7 - x) & 1) put(27 + x, 235, 235, 235);
      if (r >= 4 && r < 8) { put(22, 150, 150, 150); put(23, 150, 150, 150); }
    }
    if (v_.volume >= 0 && y >= 14 && y < 20)
      for (int x = 0; x < 200; x++) line[84 + x] = x < v_.volume * 2 ? 0xFFFF : 0x39E7;
  }
  for (const Placed &p : text_) {
    const Glyph &g = *(const Glyph *)p.glyph;
    if (p.y >= y0 + rows || p.y + g.h <= y0) continue;
    const bool two = p.font == &FONT_HAN;       // 2 bits a pixel, others have 4
    const int stride = two ? (g.w + 3) / 4 : (g.w + 1) / 2;
    for (int r = 0; r < g.h; r++) {
      const int y = p.y + r;
      if (y < y0 || y >= y0 + rows) continue;
      const uint8_t *b = p.font->bits + g.at + r * stride;
      uint16_t *line = out + (y - y0) * W;
      for (int c = 0; c < g.w; c++) {
        const int x = p.x + c, cov = two ? (b[c >> 2] >> (c & 3) * 2 & 3) * 5 : c & 1 ? b[c >> 1] >> 4 : b[c >> 1] & 15;
        if (!cov || x < 0 || x >= W) continue;
        const uint32_t a = cov * 17 * p.alpha / 255;           // white text over what is there
        const uint32_t o = line[x], R = o >> 11, G = o >> 5 & 63, B = o & 31;
        line[x] = (uint16_t)((R + (31 - R) * a / 255) << 11 | (G + (63 - G) * a / 255) << 5 | (B + (31 - B) * a / 255));
      }
    }
  }
  for (int i = 0; i < rows * W; i++) out[i] = (uint16_t)(out[i] << 8 | out[i] >> 8);
}

}  // namespace ui
