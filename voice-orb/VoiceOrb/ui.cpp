#pragma GCC optimize("O2")
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "font_han.h"

namespace ui {

static constexpr int CX = W / 2, CY = 172, PET_Y = CY - 125, GHOST_Y = 50;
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
  for (int i = 0; i < 1024; i++) sin_[i] = sinf(i * TAU / 1024);
  for (int i = 0; i < 784; i++) { const int v = i > 255 ? 255 : i; plain_.r[i] = v >> 3 << 11; plain_.g[i] = v >> 2 << 5; plain_.b[i] = v >> 3; }
  for (int i = 0; i < 784; i++) for (auto c : {&Channels::r, &Channels::g, &Channels::b}) (turned_.*c)[i] = (uint16_t)((plain_.*c)[i] << 8 | (plain_.*c)[i] >> 8);
  for (int i = 0; i < RINGS; i++) {             // brightness by distance from a ring
    const float d = (i - MID) / 4.0f;
    body_[i] = fmaxf(0, d < 0 ? .07f + .55f * expf(d / 17) : .62f * expf(-d / 8) - .006f);
    rim_[i] = .5f * expf(-d * d / 3);
  }
  now_ = look(Mode::Idle);
}

Screen::Look Screen::look(Mode m, Face f) {
  if (f == Face::Ghost || f == Face::Ape) {                  // blue light, unless something is wrong
    const Look o = look(m);
    if (m == Mode::Idle) return {{{40, 130, 230}, {40, 140, 220}, {30, 90, 200}}, 78, 4, .6f, 0};
    if (m == Mode::Speaking) return {{{60, 160, 230}, {60, 160, 230}, {40, 110, 200}}, 78, 4, 1.4f, 30};
    if (m == Mode::Thinking) return {{{130, 100, 230}, {130, 100, 230}, {90, 70, 200}}, 78, 4, 2, 0};
    return o;
  }
  if (f == Face::Eye) {                         // the battery and the charge ring go with the lens
    const float k = m == Mode::Idle ? .75f : m == Mode::Trouble ? .55f : 1;
    return {{{220 * k, 40 * k, 25 * k}, {200 * k, 45 * k, 30 * k}, {150 * k, 20 * k, 20 * k}}, 78, 4, 1, 0};
  }
  switch (m) {
    case Mode::Waiting:   return {{{0, 175, 130}, {20, 100, 205}, {90, 205, 165}}, 80, 4, .8f, 30};
    case Mode::Listening: return {{{0, 215, 150}, {30, 120, 255}, {120, 255, 190}}, 88, 6, 1.6f, 30};
    case Mode::Thinking:  return {{{255, 160, 40}, {215, 70, 30}, {120, 70, 220}}, 74, 9, 3.2f, 0};
    case Mode::Speaking:  return {{{255, 95, 80}, {255, 170, 60}, {165, 60, 225}}, 86, 6, 1.4f, 30};
    case Mode::Trouble:   return {{{170, 25, 25}, {110, 15, 30}, {80, 20, 20}}, 70, 3, .5f, 0};
    default:              return {{{20, 80, 200}, {0, 130, 150}, {70, 50, 180}}, 78, 4, .6f, 0};
  }
}

std::vector<Screen::Wrapped> Screen::wrap(const std::string &s, const Font &f, int most) {
  std::vector<Wrapped> lines;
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
    if (w + adv > most && at > start) {
      if (brk > start) { lines.push_back({start, brk, brkW}); i = next; }
      else { lines.push_back({start, at, w}); i = at; }
      start = i; w = 0; brk = 0; before = 0;
      continue;
    }
    w += adv;
  }
  if (start < s.size()) lines.push_back({start, s.size(), w});
  return lines;
}

int Screen::layout(const std::string &s, const Font &f, int top, int maxLines, uint8_t alpha, bool draw, int step) {
  const std::vector<Wrapped> lines = wrap(s, f, W - 36);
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

  const Look to = look(v.mode, v.face);
  const float k = 1 - expf(-dt * 6);
  auto ease = [k](float &a, float b) { a += (b - a) * k; if (fabsf(b - a) < .05f) a = b; };
  for (int i = 0; i < 3; i++) { ease(now_.c[i].r, to.c[i].r); ease(now_.c[i].g, to.c[i].g); ease(now_.c[i].b, to.c[i].b); }
  ease(now_.radius, to.radius); ease(now_.wobble, to.wobble); ease(now_.speed, to.speed); ease(now_.react, to.react);
  level_ += (v.level - level_) * (1 - expf(-dt * (v.level > level_ ? 30 : 9)));
  t_ += dt * now_.speed;

  // Three wobbling rings; each has its own shape, and loudness pushes them apart.
  if (v.face != Face::Eye) eye_.reset();
  if (v.face != Face::Pet) pet_.reset();
  const Head *head = v.face == Face::Ghost ? &BABY : v.face == Face::Ape ? &GORILLA : nullptr;
  if (ghost_ && head != &ghost_->head) ghost_.reset();
  if (v.mode == Mode::Setup || v.menu.page) {}
  else if (v.face == Face::Eye) {
    if (!eye_) eye_.reset(new Eye);
    eye_->frame(v.mode, level_, dt);
    reach_ = Eye::REACH;
  } else if (v.face == Face::Pet) {
    if (!pet_) pet_.reset(new Pet);
    pet_->frame(v.mode, level_, {now_.c[0].r, now_.c[0].g, now_.c[0].b}, dt);
    reach_ = 0;
  } else if (head) {
    if (!ghost_) ghost_.reset(new Ghost(*head));
    ghost_->frame(v.mode, level_, dt);
    reach_ = 0;
  } else {
    float top = 0;
    for (int l = 0; l < 3; l++) {
      const float ph = l * 2.1f, amp = now_.wobble + level_ * now_.react * .45f;
      const float base = now_.radius - l * 5 + level_ * now_.react * (1 - l * .25f) + 2.5f * sinf(t_ * 1.3f + ph);
      // sin(nq + p) = sin(nq) cos(p) + cos(nq) sin(p), so that a table does nearly all of it.
      const float p2 = t_ * (1.1f + l * .3f) + ph, p3 = ph * 2 - t_ * (1.7f - l * .4f), p5 = t_ * 2.3f + ph * 3;
      const float s2 = amp * .55f * cosf(p2), c2 = amp * .55f * sinf(p2), s3 = amp * .35f * cosf(p3), c3 = amp * .35f * sinf(p3),
                  s5 = amp * .20f * cosf(p5), c5 = amp * .20f * sinf(p5);
      for (int a = 0; a < 1024; a++) {
        const int i2 = a * 2 & 1023, i3 = a * 3 & 1023, i5 = a * 5 & 1023;
        float r = base + s2 * sin_[i2] + c2 * sin_[(i2 + 256) & 1023] + s3 * sin_[i3] + c3 * sin_[(i3 + 256) & 1023] +
                  s5 * sin_[i5] + c5 * sin_[(i5 + 256) & 1023];
        r = r < 24 ? 24 : r > 159 ? 159 : r;    // keeps orbRow() inside its tables
        radius_[a][l] = (int16_t)(r * 4);
        if (r > top) top = r;
      }
      const Rgb c = now_.c[l];
      if (c.r == glowOf_[l].r && c.g == glowOf_[l].g && c.b == glowOf_[l].b) continue;
      glowOf_[l] = c;
      for (int i = 0; i < RINGS; i++) {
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
  if (v.menu.page) menuText();
  const uint8_t alpha = (uint8_t)(fade_ * 255);
  if (v.menu.page) {}
  else if (v.mode == Mode::Setup) {
    layout(v.caption, FONT_BIG, 296, 3, alpha, true);
  } else if (!v.caption.empty() && canDraw(v.caption)) {
    const int n = layout(v.caption, FONT_BIG, 0, 99, 0, false);
    if (n <= 3) layout(v.caption, FONT_BIG, 311 + (3 - n) * 12, 3, alpha, true);
    else if (hasWide(v.caption)) layout(v.caption, FONT_BIG, 306, 4, alpha, true, 29);   // Chinese has one size
    else layout(v.caption, FONT_SMALL, 306, 4, alpha, true);
  }
  if (!v.note.empty() && !v.menu.page) {
    const int n = layout(v.note, FONT_SMALL, 0, 99, 0, false);
    layout(v.note, FONT_SMALL, 438 - n * FONT_SMALL.line, 3, 150, true);
  }
  if (!v.time.empty() && !v.menu.page && v.mode != Mode::Setup) left(v.time, FONT_SMALL, 46, 44, W, 170, 0);
  if (!v.menu.page && v.mode != Mode::Setup) {  // further out than the line above, clear of the ring and the pet's ears
    left(v.cost, FONT_SMALL, 36, 65, W, 130, 0);
    left(v.context, FONT_SMALL, W - 36 - width(v.context, FONT_SMALL), 65, W, 130, 0);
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
  damageKeys();
}

static int breath(float t) { return (int)(12 * sinf(t * 3)) * 4; }              // of the little battery while it charges

// Everything but the orb changes rarely. A number for each strip tells when it did.
void Screen::damageKeys() {
  auto mix = [](uint32_t &h, uint32_t v) { h = (h ^ v) * 16777619u; h ^= h >> 15; };
  uint32_t all = 2166136261u;
  const Menu &m = v_.menu;
  mix(all, m.page | (v_.mode == Mode::Setup ? 64 : 0));
  if (m.page) {
    mix(all, (int)m.scroll); mix(all, m.key); mix(all, m.version); mix(all, (int)(m.progress * 1000)); mix(all, m.button.size());
    for (auto &r : m.rows) mix(all, r.checked | r.pressed << 1);
  } else if (v_.mode == Mode::Setup) for (uint8_t c : v_.code) mix(all, c);
  for (int s = 0; s < STRIPS; s++) key_[s] = all;
  for (const Placed &p : text_) {
    const int a = p.y, b = p.y + ((const Glyph *)p.glyph)->h * p.scale;
    for (int s = a < 0 ? 0 : a / ROWS; s < STRIPS && s * ROWS < b; s++) {
      mix(key_[s], p.x << 16 ^ p.y); mix(key_[s], (uint32_t)(uintptr_t)p.glyph); mix(key_[s], p.alpha | p.scale << 8 | p.clip << 16);
    }
  }
  if (showsBattery()) {
    uint32_t h = v_.battery << 2 | v_.charging << 1 | v_.full;
    mix(h, batteryX_);
    mix(h, (int)now_.c[0].r << 16 | (int)now_.c[0].g << 8 | (int)now_.c[0].b);
    if (v_.charging) mix(h, breath(t_));
    for (int s = 32 / ROWS; s * ROWS < 44; s++) mix(key_[s], h);
  }
  for (int s = 14 / ROWS; s * ROWS < 20; s++) mix(key_[s], v_.volume);
  const bool orb = !m.page && v_.mode != Mode::Setup;
  const float far = fmaxf(reach_, ring_ > 0 ? 137 : 0);
  for (int s = 0; s < STRIPS; s++) {
    const int a = s * ROWS, b = a + ROWS - 1, dy = CY < a ? a - CY : CY > b ? CY - b - 1 : 0;
    const float in = far * far - (float)dy * dy;
    half_[s] = orb && in > 0 ? (int16_t)fminf(BOX / 2, ceilf(sqrtf(in)) + 1) : 0;
    still_[s] = 0;
    if (orb && ghost_ && b >= GHOST_Y && a < GHOST_Y + Ghost::TALL && half_[s] < Ghost::WIDE / 2) half_[s] = Ghost::WIDE / 2;
    if (orb && pet_ && b >= PET_Y && a < PET_Y + Pet::TALL) {
      if (half_[s] < Pet::WIDE / 2) half_[s] = Pet::WIDE / 2;
      if (ring_ <= 0) still_[s] = pet_->key(a - PET_Y, ROWS);
    }
  }
}

bool Screen::damage(int s, int &x0, int &x1) {
  int h = half_[s] > shownHalf_[s] ? half_[s] : shownHalf_[s];
  if (still_[s] && still_[s] == shownStill_[s]) h = 0;
  shownStill_[s] = still_[s];
  const bool all = !fresh_ || key_[s] != shown_[s];
  shown_[s] = key_[s];
  shownHalf_[s] = half_[s];
  if (s == STRIPS - 1) fresh_ = true;
  x0 = all ? 0 : (CX - h) & ~1;                 // the panel wants even columns
  x1 = all ? W : (CX + h + 1) & ~1;
  return all || h;
}

int Screen::width(const std::string &s, const Font &f) {
  int w = 0;
  for (size_t i = 0; i < s.size();) { const Font *from; if (const Glyph *g = find(f, decode(s, i), from)) w += g->advance; }
  return w;
}

void Screen::left(const std::string &s, const Font &f, int x, int baseline, int right, uint8_t alpha, int clip) {
  std::string t = s;
  while (x + width(t, f) > right && t.size() > 4) t = t.substr(0, t.size() - 4) + "...";
  for (size_t i = 0; i < t.size();) {
    const Font *from;
    const Glyph *g = find(f, decode(t, i), from);
    if (!g) continue;
    if (g->w) text_.push_back({x + g->x, baseline + g->y, from, g, alpha, (int16_t)clip});
    x += g->advance;
  }
}

static constexpr int STEP = 29;                 // of a line of history
void Screen::storyText() {
  const Menu &m = v_.menu;
  if (m.story && m.version != saidVersion_) {
    saidVersion_ = m.version;
    said_.clear();
    int y = 6;
    for (auto &r : *m.story) {
      said_.push_back({r.small.data(), r.small.size(), y + 18, true, r.mine});
      y += 26;
      for (auto &l : wrap(std::string(r.text, r.size), FONT_BIG, W - 62)) { said_.push_back({r.text + l.a, l.b - l.a, y + 21, false, r.mine}); y += STEP; }
      y += 16;
    }
    storyHigh_ = y;
  }
  if (!m.story || m.story->empty()) {
    storyHigh_ = 0;
    left("Nothing here yet", FONT_BIG, 34, MENU_TOP + 34, W, 200, 0); left("Your chats will show up here.", FONT_SMALL, 34, MENU_TOP + 62, W, 150, 0); return; }
  const int top = MENU_TOP - (int)m.scroll;
  for (auto &l : said_) if (top + l.y > MENU_TOP - 10 && top + l.y < H + 30) left(std::string(l.text, l.size), l.small ? FONT_SMALL : FONT_BIG, 34, top + l.y, W, l.small ? 140 : l.mine ? 190 : 255, MENU_TOP);
}

void Screen::menuText() {
  const Menu &m = v_.menu;
  left(m.title, FONT_BIG, 60, 60, W - 130, 255, 0);
  if (m.page == Menu::Story) { storyText(); return; }
  if (m.page == Menu::Info) { infoText(); return; }
  if (m.page == Menu::Dial) {
    auto middle = [&](const std::string &s, const Font &f, int x, int y, int scale) {
      const size_t from = text_.size();
      int at = x - width(s, f) * scale / 2;
      for (size_t i = 0; i < s.size();) {
        const Font *in;
        const Glyph *g = find(f, decode(s, i), in);
        if (!g) continue;
        if (g->w) text_.push_back({at + g->x * scale, y + g->y * scale, in, g, 255, 0, (uint8_t)scale});
        at += g->advance * scale;
      }
      (void)from;
    };
    char b[8];
    snprintf(b, sizeof b, "%02d", m.hour); middle(b, FONT_BIG, W / 4 + 8, 226, 3);
    snprintf(b, sizeof b, "%02d", m.minute); middle(b, FONT_BIG, W * 3 / 4 - 8, 226, 3);
    middle(":", FONT_BIG, W / 2, 222, 3);
    middle("Save", FONT_BIG, W / 2, DIAL_SAVE + 49, 1);
    return;
  }
  const bool list = m.page == Menu::List;
  const int pitch = list ? LIST_ROW : MENU_ROW;
  int y = MENU_TOP - (int)m.scroll;
  for (auto &r : m.rows) {
    if (y > -pitch && y < H) {
      if (list) {
        left(r.name, FONT_BIG, MENU_X + 18, y + (r.small.empty() ? 39 : 28), W - 62, 255, MENU_TOP);
        left(r.small, FONT_SMALL, MENU_X + 18, y + 51, W - 30, 150, MENU_TOP);
      } else { left(r.small, FONT_SMALL, MENU_X + 18, y + 25, W - 62, 150, MENU_TOP); left(r.name, FONT_BIG, MENU_X + 18, y + 53, W - 66, 255, MENU_TOP); }
    }
    y += pitch;
  }
  if (!m.foot.empty()) left(m.foot, FONT_SMALL, MENU_X + 18, y + 26, W - 24, 150, MENU_TOP);
}

void Screen::infoText() {
  const Menu &m = v_.menu;
  int y = MENU_TOP + 18;
  for (auto &l : m.lines) {
    left(l.name, FONT_SMALL, 28, y, W, 150, 0);
    left(l.value, FONT_SMALL, W - 28 - width(l.value, FONT_SMALL), y, W, 255, 0);
    y += INFO_LINE;
  }
  y += 14;
  for (auto &l : wrap(m.big, FONT_BIG, W - 62)) { left(m.big.substr(l.a, l.b - l.a), FONT_BIG, 34, y, W, 255, 0); y += 34; }
  for (auto &l : wrap(m.foot, FONT_SMALL, W - 62)) { left(m.foot.substr(l.a, l.b - l.a), FONT_SMALL, 34, y, W, 170, 0); y += 26; }
  if (!m.button.empty()) left(m.button, FONT_BIG, (W - width(m.button, FONT_BIG)) / 2, DIAL_SAVE + 49, W, 255, 0);
}

static uint16_t rgb(int r, int g, int b) { return (uint16_t)(r >> 3 << 11 | g >> 2 << 5 | b >> 3); }

void Screen::menuRow(int y, uint16_t *line) const {
  const Menu &m = v_.menu;
  memset(line, 0, W * 2);
  auto chevron = [&](int cx, int cy, int way) {           // way: 1 down, -1 up
    const int d = (cy - y) * way;
    if (d < -4 || d > 4) return;
    for (int s : {-1, 1}) for (int k = 0; k < 3; k++) line[cx + s * (d + 5) + k - 1] = rgb(63, 208, 176);
  };
  constexpr int R = 16;
  auto box = [&](int x0, int x1, int r, int high, uint16_t fill) {      // row r of a rounded box
    if (r < 0 || r >= high) return;
    const int e = r < R ? R - r : r >= high - R ? r - (high - R) + 1 : 0;
    const int in = e ? R - (int)sqrtf((float)(R * R - e * e)) : 0;
    for (int x = x0 + in; x < x1 - in; x++) line[x] = fill;
  };
  const uint16_t plain = rgb(18, 22, 34), lit = rgb(24, 74, 70), pick = rgb(14, 44, 44);
  if (m.page == Menu::List || m.page == Menu::Dial || m.page == Menu::Info) chevron(38, 52, -1);
  else for (int s : {-1, 1}) { const int d = (y - 52) * s; if (d >= 0 && d <= 8) for (int k = 0; k < 3; k++) line[(m.page == Menu::Settings ? 34 + d : 42 - d) + k] = rgb(63, 208, 176); }   // towards the orb
  if (y < MENU_TOP) return;
  if (m.page == Menu::Info) {
    if (!m.button.empty()) box(60, W - 60, y - DIAL_SAVE - 8, 66, m.key == 4 ? lit : rgb(18, 92, 80));
    if (m.progress >= 0 && y >= 318 && y < 328) for (int x = 34; x < W - 34; x++) line[x] = x - 34 < m.progress * (W - 68) ? rgb(63, 208, 176) : plain;
    return;
  }
  if (m.page == Menu::Dial) {
    for (int c = 0; c < 2; c++) {
      const int x0 = c ? W / 2 + 8 : 28, x1 = c ? W - 28 : W / 2 - 8, cx = (x0 + x1) / 2;
      box(x0, x1, y - DIAL_UP, DIAL_KEY, m.key == c * 2 ? lit : plain);
      box(x0, x1, y - DIAL_DOWN, DIAL_KEY, m.key == c * 2 + 1 ? lit : plain);
      chevron(cx, DIAL_UP + DIAL_KEY / 2, -1);
      chevron(cx, DIAL_DOWN + DIAL_KEY / 2, 1);
    }
    box(60, W - 60, y - DIAL_SAVE - 8, 66, m.key == 4 ? lit : rgb(18, 92, 80));
    return;
  }
  if (m.page == Menu::Story) {                  // a bar beside the user's own words
    const int at = y - MENU_TOP + (int)m.scroll;
    for (auto &l : said_) if (l.mine && at >= l.y - (l.small ? 14 : 24) && at < l.y + (l.small ? 12 : 6)) { for (int x = 20; x < 23; x++) line[x] = rgb(63, 208, 176); break; }
    return;
  }
  const bool list = m.page == Menu::List;
  const int pitch = list ? LIST_ROW : MENU_ROW, at = y - MENU_TOP + (int)m.scroll;
  const int n = at / pitch, r = at % pitch, high = pitch - 6;
  if (n >= (int)m.rows.size() || r >= high) return;
  const Menu::Row &row = m.rows[n];
  box(MENU_X, W - MENU_X, r, high, row.pressed ? lit : row.checked ? pick : plain);
  if (!list) chevron(W - MENU_X - 26, y - r + high / 2, 1);
  else if (row.checked) {
    const int d = r - 22;
    if (d > -6 && d < 6) { const int h = (int)sqrtf(36.0f - d * d); for (int x = -h; x <= h; x++) line[W - MENU_X - 26 + x] = rgb(63, 208, 176); }
  }
}

void Screen::orbRow(int y, uint32_t *acc) const {
  const int ly = y - (CY - BOX / 2);
  if (ghost_) { ghost_->row(y - GHOST_Y, acc + CX - Ghost::WIDE / 2); return; }
  if (pet_) { pet_->row(y - PET_Y, acc + CX - Pet::WIDE / 2); return; }
  if (eye_) { if (ly >= 0 && ly < BOX) eye_->row(y - CY, lut_ + ly * BOX, BOX / 2, acc + CX - BOX / 2); return; }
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
      s += glow_[l][r - radius_[a][l] + MID];   // 10 bits a channel leaves room for the sum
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
      if (pet_ && acc[CX - BOX / 2 + x]) continue;                            // the pet sits in front
      acc[CX - BOX / 2 + x] += ch(c.r) << 20 | ch(c.g) << 10 | ch(c.b);
    }
}

static const uint8_t DITHER[4] = {0, 5, 7, 2};

bool Screen::orbOnly(int y0, int rows, int x0, int x1) const {
  if (eye_ || pet_ || ghost_ || v_.menu.page || v_.mode == Mode::Setup || ring_ > 0) return false;
  if ((showsBattery() && y0 < 44 && y0 + rows > 32) || (v_.volume >= 0 && y0 < 20 && y0 + rows > 14)) return false;
  for (const Placed &p : text_) {
    const Glyph &g = *(const Glyph *)p.glyph;
    if (p.y < y0 + rows && p.y + g.h * p.scale > y0 && p.x < x1 && p.x + g.w * p.scale > x0) return false;
  }
  return true;
}

// The same as orbRow() and the way it is turned into pixels in strip(), but in one go. Most of the
// screen's work is here.
void Screen::orbLine(int y, uint16_t *line, int x0, int x1) const {
  const int ly = y - (CY - BOX / 2);
  const float dy = y - CY + .5f, in = reach_ * reach_ - dy * dy;
  int half = ly < 0 || ly >= BOX || in <= 0 ? 0 : (int)sqrtf(in);
  if (half > CX - x0) half = CX - x0;
  if (half > x1 - CX) half = x1 - CX;
  memset(line + x0, 0, (CX - half - x0) * 2);
  memset(line + CX + half, 0, (x1 - CX - half) * 2);
  if (!half) return;
  auto dither = [&](int x) { const uint32_t d = DITHER[(x & 1) | (y & 1) << 1]; return d << 20 | d >> 1 << 10 | d; };
  const uint32_t d0 = dither(CX - half), d1 = dither(CX - half + 1);
  const uint32_t *lut = lut_ + ly * BOX + BOX / 2 - half, *g0 = glow_[0] + MID, *g1 = glow_[1] + MID, *g2 = glow_[2] + MID;
  const uint16_t *R = turned_.r, *G = turned_.g, *B = turned_.b;
  uint16_t *o = line + CX - half;
  auto pixel = [&](uint32_t d) {
    const uint32_t p = *lut++;
    const int r = p >> 16;
    const int16_t *at = radius_[p & 1023];
    const uint32_t s = d + g0[r - at[0]] + g1[r - at[1]] + g2[r - at[2]];
    *o++ = R[s >> 20] | G[s >> 10 & 1023] | B[s & 1023];
  };
  for (int n = half; n--;) { pixel(d0); pixel(d1); }
}

void Screen::strip(int y0, int rows, uint16_t *out, int x0, int x1) const {
  if (orbOnly(y0, rows, x0, x1)) {
    for (int y = y0; y < y0 + rows; y++) orbLine(y, out + (y - y0) * (x1 - x0) - x0, x0, x1);
    return;
  }
  uint32_t acc[W];
  const int wide = x1 - x0;
  for (int y = y0; y < y0 + rows; y++) {
    uint16_t *line = out + (y - y0) * wide - x0;
    if (v_.menu.page) menuRow(y, line);
    else if (v_.mode == Mode::Setup) {
      memset(line, 0, W * 2);
      if (v_.codeSize) {
        const int m = 252 / (v_.codeSize + 6), side = m * (v_.codeSize + 6);
        const int left = (W - side) / 2, yy = y - 24;
        if (yy >= 0 && yy < side)
          for (int x = 0; x < side; x++) {
            const int qx = x / m - 3, qy = yy / m - 3;
            const bool dark = qx >= 0 && qy >= 0 && qx < v_.codeSize && qy < v_.codeSize && v_.code[qy * v_.codeSize + qx];
            line[left + x] = dark ? 0 : 0xFFFF;
          }
      }
    } else {
      memset(acc, 0, sizeof acc);
      orbRow(y, acc);
      if (ring_ > 0) ringRow(y, acc);
      for (int x = x0; x < x1; x++) {
        const uint32_t s = acc[x];
        if (!s) { line[x] = 0; continue; }
        const uint32_t dt = DITHER[(x & 1) | (y & 1) << 1];
        line[x] = plain_.r[(s >> 20) + dt] | plain_.g[(s >> 10 & 1023) + (dt >> 1)] | plain_.b[(s & 1023) + dt];
      }
    }
    if (showsBattery() && y >= 32 && y < 44) {   // 22 x 12 with a tip, filled in the orb's own colour
      const int r = y - 32, fill = (v_.battery * 18 + 99) / 100;
      Rgb c = v_.battery <= 15 && !v_.charging ? Rgb{255, 80, 60} : v_.full ? Rgb{60, 220, 140} : Rgb{(float)(int)now_.c[0].r, (float)(int)now_.c[0].g, (float)(int)now_.c[0].b};
      const float up = 90 + (v_.charging ? breath(t_) : 0);
      auto put = [&](int x, float R, float G, float B) {
        auto k = [](float v) { return v < 0 ? 0u : v > 255 ? 255u : (uint32_t)v; };
        if (batteryX_ + x >= x0 && batteryX_ + x < x1) line[batteryX_ + x] = (uint16_t)(k(R) >> 3 << 11 | k(G) >> 2 << 5 | k(B) >> 3);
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
      for (int x = x0 > 84 ? x0 - 84 : 0; x < 200 && 84 + x < x1; x++) line[84 + x] = x < v_.volume * 2 ? 0xFFFF : 0x39E7;
  }
  for (const Placed &p : text_) {
    const Glyph &g = *(const Glyph *)p.glyph;
    const int k = p.scale;
    if (p.y >= y0 + rows || p.y + g.h * k <= y0 || p.x >= x1 || p.x + g.w * k <= x0) continue;
    const bool two = p.font == &FONT_HAN;       // 2 bits a pixel, others have 4
    const int stride = two ? (g.w + 3) / 4 : (g.w + 1) / 2;
    for (int r = 0; r < g.h * k; r++) {
      const int y = p.y + r;
      if (y < y0 || y >= y0 + rows || y < p.clip) continue;
      const uint8_t *b = p.font->bits + g.at + r / k * stride;
      uint16_t *line = out + (y - y0) * wide - x0;
      for (int q = 0; q < g.w * k; q++) {
        const int c = q / k, x = p.x + q;
        int cov;
        if (k > 1) {                            // the big digits of the dial: smooth between the pixels
          auto at = [&](int u, int v) { return u < 0 || v < 0 || u >= g.w || v >= g.h ? 0 : u & 1 ? p.font->bits[g.at + v * stride + (u >> 1)] >> 4 : p.font->bits[g.at + v * stride + (u >> 1)] & 15; };
          const float fx = (q + .5f) / k - .5f, fy = (r + .5f) / k - .5f;
          const int u = (int)floorf(fx), v = (int)floorf(fy);
          const float a = fx - u, d = fy - v;
          const float e = (at(u, v) * (1 - a) + at(u + 1, v) * a) * (1 - d) + (at(u, v + 1) * (1 - a) + at(u + 1, v + 1) * a) * d;
          cov = (int)fminf(15, fmaxf(0, (e - 7.5f) * 2 + 7.5f));
        } else cov = two ? (b[c >> 2] >> (c & 3) * 2 & 3) * 5 : c & 1 ? b[c >> 1] >> 4 : b[c >> 1] & 15;
        if (!cov || x < x0 || x >= x1) continue;
        const uint32_t a = cov * 17 * p.alpha / 255;           // white text over what is there
        const uint32_t o = line[x], R = o >> 11, G = o >> 5 & 63, B = o & 31;
        line[x] = (uint16_t)((R + (31 - R) * a / 255) << 11 | (G + (63 - G) * a / 255) << 5 | (B + (31 - B) * a / 255));
      }
    }
  }
  uint32_t *two = (uint32_t *)(void *)out;      // an even number of columns, so two at a time
  for (int i = rows * wide / 2; i--; two++) *two = (*two & 0x00FF00FF) << 8 | (*two >> 8 & 0x00FF00FF);
}

}  // namespace ui
