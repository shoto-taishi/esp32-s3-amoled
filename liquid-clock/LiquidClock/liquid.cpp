#include "liquid.h"

#pragma GCC optimize("O2")             // the Arduino IDE builds for size by default

#include <math.h>
#include <initializer_list>
#include <string.h>

#ifdef __XTENSA__
#include <esp_attr.h>
#define HOT IRAM_ATTR
#else
#define HOT
#endif

// Optional timing hook used by the emulator build.
#ifdef LIQUID_PROFILE
extern "C" void liquidMark(int stage);
#define MARK(n) liquidMark(n)
#else
#define MARK(n)
#endif

namespace liquid {

// ---- Tuning --------------------------------------------------------------
static constexpr float GRAVITY = 85.0f;     // cells/s^2 for 1 g
static constexpr float MAX_SPEED = 42.0f;   // cells/s, keeps a step under one cell
static constexpr float RADIUS = 0.36f;      // particle radius in cells
static constexpr float FLIP = 0.93f;        // 1 = splashy, 0 = syrup
static constexpr int PRESSURE_STEPS = 18;
static constexpr float OVERRELAX = 1.8f;
static constexpr float STROKE = 1.95f;      // half thickness of the digits, cells
static constexpr float DIGIT_W = 17, DIGIT_H = 22, GAP = 3.6f;
static constexpr float CORNER = 5.0f;       // rounded screen corners, cells
static constexpr float MORPH_SECONDS = 0.9f;

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int at(int i, int j) { return j * NX + i; }
static inline int nd(int i, int j) { return j * MX + i; }

// ---- Digits as strokes ----------------------------------------------------
struct Strokes {
  float ax[72], ay[72], bx[72], by[72];
  int n = 0;
  float cx = 0, cy = 0;
  void move(float x, float y) { cx = x; cy = y; }
  void line(float x, float y) {
    if (n < 72) { ax[n] = cx; ay[n] = cy; bx[n] = x; by[n] = y; n++; }
    move(x, y);
  }
  void arc(float ox, float oy, float rx, float ry, float a0, float a1, int k, bool join = false) {
    for (int i = 0; i <= k; i++) {
      float a = (a0 + (a1 - a0) * i / k) * 0.01745329f;
      float x = ox + rx * cosf(a), y = oy + ry * sinf(a);
      if (i || join) line(x, y); else move(x, y);
    }
  }
};

// Unit box, y down, angles clockwise from +x.
static void digitStrokes(int d, Strokes &s) {
  switch (d) {
    case 0:
      s.arc(.5f, .34f, .5f, .34f, 180, 360, 20);
      s.arc(.5f, .66f, .5f, .34f, 0, 180, 20, true);
      s.line(0, .34f);
      break;
    case 1: s.move(.16f, .2f); s.line(.56f, 0); s.line(.56f, 1); break;
    case 2:
      s.arc(.5f, .3f, .48f, .3f, 185, 390, 22);
      s.line(.02f, 1); s.line(1, 1);
      break;
    case 3:
      s.arc(.46f, .245f, .45f, .245f, 205, 450, 22);
      s.arc(.46f, .745f, .52f, .255f, 270, 515, 24);
      break;
    case 4: s.move(.74f, 1); s.line(.74f, 0); s.line(0, .69f); s.line(1, .69f); break;
    case 5:
      s.move(.92f, 0); s.line(.12f, 0); s.line(.07f, .46f);
      s.arc(.47f, .68f, .53f, .32f, 222, 505, 28, true);
      break;
    case 6:
    case 9:
      s.arc(.5f, .69f, .5f, .31f, 0, 360, 32);
      s.move(0, .69f);
      for (int i = 1; i <= 12; i++) {       // stem: quadratic curve
        const float t = i / 12.0f, q = 1 - t;
        s.line(2 * q * t * .0f + t * t * .72f, q * q * .69f + 2 * q * t * .26f);
      }
      break;
    case 7: s.move(0, 0); s.line(1, 0); s.line(.34f, 1); break;
    case 8:
      s.arc(.5f, .24f, .42f, .24f, 0, 360, 28);
      s.arc(.5f, .74f, .5f, .26f, 0, 360, 32);
      break;
  }
  if (d == 9)
    for (int i = 0; i < s.n; i++) {
      s.ax[i] = 1 - s.ax[i]; s.bx[i] = 1 - s.bx[i];
      s.ay[i] = 1 - s.ay[i]; s.by[i] = 1 - s.by[i];
    }
}

// Signed distance (cells) to the four digits in shown_, written into to_.
void Clock::buildTarget() {
  const float left = (NX - 2 - 2 * DIGIT_W - GAP) / 2, top = (NY - 2 - 2 * DIGIT_H - GAP) / 2;
  for (int i = 0; i < MX * MY; i++) to_[i] = 12 * 256;
  for (int q = 0; q < 4; q++) {
    if (shown_[q] < 0) continue;
    Strokes s;
    digitStrokes(shown_[q], s);
    const float ox = left + (q & 1) * (DIGIT_W + GAP) + STROKE;
    const float oy = top + (q >> 1) * (DIGIT_H + GAP) + STROKE;
    const float sx = DIGIT_W - 2 * STROKE, sy = DIGIT_H - 2 * STROKE;
    for (int k = 0; k < s.n; k++) {
      s.ax[k] = ox + s.ax[k] * sx; s.bx[k] = ox + s.bx[k] * sx;
      s.ay[k] = oy + s.ay[k] * sy; s.by[k] = oy + s.by[k] * sy;
    }
    const int i0 = clampi((int)((ox - STROKE - 6) * 2), 0, MX - 1), i1 = clampi((int)((ox + sx + STROKE + 6) * 2), 0, MX - 1);
    const int j0 = clampi((int)((oy - STROKE - 6) * 2), 0, MY - 1), j1 = clampi((int)((oy + sy + STROKE + 6) * 2), 0, MY - 1);
    for (int j = j0; j <= j1; j++)
      for (int i = i0; i <= i1; i++) {
        const float x = i * .5f, y = j * .5f;
        float best = 1e9f;
        for (int k = 0; k < s.n; k++) {
          const float dx = s.bx[k] - s.ax[k], dy = s.by[k] - s.ay[k];
          const float px = x - s.ax[k], py = y - s.ay[k];
          const float t = clampf((px * dx + py * dy) / (dx * dx + dy * dy + 1e-9f), 0, 1);
          const float ex = px - t * dx, ey = py - t * dy, dd = ex * ex + ey * ey;
          if (dd < best) best = dd;
        }
        const int v = (int)((sqrtf(best) - STROKE) * 256);
        if (v < to_[nd(i, j)]) to_[nd(i, j)] = (int16_t)v;
      }
  }
}

void Clock::showDigits(bool animate) {
  int h = hour_;
  if (!use24_) h = h % 12 ? h % 12 : 12;
  const int want[4] = {(!use24_ && h < 10) ? -1 : h / 10, h % 10, minute_ / 10, minute_ % 10};
  if (!memcmp(want, shown_, sizeof want)) return;
  memcpy(shown_, want, sizeof want);
  for (int i = 0; i < MX * MY; i++) from_[i] = sdf_[i];
  buildTarget();
  morphT_ = animate ? 0 : 1;
  if (!animate) {
    for (int i = 0; i < MX * MY; i++) sdf_[i] = to_[i];
    rebuildSolids();
  }
}

void Clock::morph(float dt) {
  if (morphT_ >= 1) return;
  morphT_ += dt / (setting_ ? 0.25f : MORPH_SECONDS);
  if (morphT_ > 1) morphT_ = 1;
  const float t = morphT_ * morphT_ * (3 - 2 * morphT_);
  for (int i = 0; i < MX * MY; i++) sdf_[i] = (int16_t)(from_[i] + (to_[i] - from_[i]) * t);
  rebuildSolids();
}

void Clock::rebuildSolids() {
  for (int j = 0; j < NY; j++)
    for (int i = 0; i < NX; i++) {
      bool solid = i == 0 || j == 0 || i == NX - 1 || j == NY - 1;
      if (!solid) {
        solid = sdf_[nd((i - 1) * 2 + 1, (j - 1) * 2 + 1)] < 0;
        const float x = i + .5f, y = j + .5f;
        const float cx = clampf(x, 1 + CORNER, NX - 1 - CORNER), cy = clampf(y, 1 + CORNER, NY - 1 - CORNER);
        const float dx = x - cx, dy = y - cy;
        if (dx * dx + dy * dy > CORNER * CORNER) solid = true;
      }
      open_[at(i, j)] = !solid;
    }
}

HOT float Clock::sampleSdf(float x, float y, float &nx, float &ny) const {
  const float fx = clampf((x - 1) * 2, 0, MX - 1.001f), fy = clampf((y - 1) * 2, 0, MY - 1.001f);
  const int i = (int)fx, j = (int)fy;
  const float tx = fx - i, ty = fy - j;
  const int16_t *p = &sdf_[nd(i, j)];
  constexpr float k = 1 / 256.0f;
  const float a = p[0] * k, b = p[1] * k, c = p[MX] * k, d = p[MX + 1] * k;
  nx = (b - a) * (1 - ty) + (d - c) * ty;
  ny = (c - a) * (1 - tx) + (d - b) * tx;
  return (a * (1 - tx) + b * tx) * (1 - ty) + (c * (1 - tx) + d * tx) * ty;
}

// ---- Life cycle -------------------------------------------------------------
void Clock::begin(int hour, int minute, bool use24h, int palette, int16_t *scratch) {
  from_ = scratch; to_ = scratch + MX * MY;
  hour_ = hour; minute_ = minute; use24_ = use24h;
  palette_ = clampi(palette, 0, PALETTES - 1);
  for (int i = 0; i < MX * MY; i++) sdf_[i] = 12 * 256;
  showDigits(false);
  spawn();
}

void Clock::spawn() {
  n_ = 0;
  uint32_t r = 12345;
  const float step = RADIUS * 2.0f;
  int row = 0;
  for (float y = 1.4f; y < NY - 1.4f && n_ < MAX_PARTICLES; y += step * .87f, row++)
    for (float x = 1.4f + (row & 1) * RADIUS; x < NX - 1.4f && n_ < MAX_PARTICLES; x += step) {
      float a, b;
      if (!open_[at((int)x, (int)y)] || sampleSdf(x, y, a, b) < RADIUS) continue;
      r = r * 1664525u + 1013904223u;
      x_[n_] = x + ((r >> 24) / 255.0f - .5f) * .05f; y_[n_] = y;
      vx_[n_] = vy_[n_] = 0; ht_[n_] = .25f;
      n_++;
    }
  rest_ = 0;
}

void Clock::setTime(int hour, int minute) {
  if (setting_ || (hour == hour_ && minute == minute_)) return;
  hour_ = hour; minute_ = minute;
  showDigits(true);
}
bool Clock::takeTimeSet(int &h, int &m) {
  if (!saved_) return false;
  saved_ = false; h = hour_; m = minute_;
  return true;
}
bool Clock::takePrefsChanged() { bool p = prefs_; prefs_ = false; return p; }
void Clock::nextPalette() {
  palette_ = (palette_ + 1) % PALETTES; prefs_ = true;
  for (int i = 0; i < n_; i++) ht_[i] = 1;
}
void Clock::toggleSetting() {
  setting_ = !setting_;
  idle_ = 0;
  if (!setting_ && adjusted_) saved_ = true;
  adjusted_ = false;
}

// Drag pushes the liquid. Double tap changes colour. Holding still opens and
// closes time setting, where dragging up or down turns the hours or minutes.
void Clock::gestures(float dt, const Input &in) {
  sinceTap_ += dt;
  touchVx_ = touchVy_ = 0;
  if (in.touch && !down_) {
    down_ = true; moved_ = held_ = false; downT_ = 0; dragAcc_ = 0;
    downX_ = lastX_ = in.tx; downY_ = lastY_ = in.ty;
  } else if (in.touch) {
    downT_ += dt;
    const float dx = in.tx - lastX_, dy = in.ty - lastY_;
    if (fabsf(in.tx - downX_) + fabsf(in.ty - downY_) > 18) moved_ = true;
    if (!moved_ && !held_ && downT_ > .8f) { held_ = true; toggleSetting(); }
    if (setting_ && moved_ && !held_) {
      idle_ = 0;
      dragAcc_ -= dy;
      const int steps = (int)(dragAcc_ / 26);
      if (steps) {
        dragAcc_ -= steps * 26;
        if (downY_ < SCREEN_H / 2) hour_ = ((hour_ + steps) % 24 + 24) % 24;
        else minute_ = ((minute_ + steps) % 60 + 60) % 60;
        adjusted_ = true;
        showDigits(true);
      }
    } else if (!setting_) {
      const float k = 1 / (CELL * dt);
      touchVx_ = clampf(dx * k, -MAX_SPEED, MAX_SPEED);
      touchVy_ = clampf(dy * k, -MAX_SPEED, MAX_SPEED);
    }
    lastX_ = in.tx; lastY_ = in.ty;
  } else if (down_) {
    down_ = false;
    if (!moved_ && !held_ && downT_ < .35f) {
      if (sinceTap_ < .4f && fabsf(downX_ - tapX_) + fabsf(downY_ - tapY_) < 70) {
        sinceTap_ = 9;
        if (setting_) { use24_ = !use24_; prefs_ = true; idle_ = 0; showDigits(true); }
        else nextPalette();
      } else { sinceTap_ = 0; tapX_ = downX_; tapY_ = downY_; }
    }
  }
  if (setting_ && !in.touch && (idle_ += dt) > 8) toggleSetting();
}

// ---- Simulation ---------------------------------------------------------------
void Clock::step(float dt, const Input &in) {
  dt = clampf(dt, .004f, .028f);
  time_ += dt;
  gestures(dt, in);
  morph(dt);        MARK(0);
  integrate(dt, in); MARK(1);
  separate();       MARK(2);
  collide();        MARK(3);
  toGrid();         MARK(4);
  solve();          MARK(5);
  fromGrid();       MARK(6);
  const float want = setting_ ? .62f + .38f * sinf(time_ * 7) : .8f;
  glow_ += (want - glow_) * .25f;
}

HOT void Clock::integrate(float dt, const Input &in) {
  float gx = clampf(in.gx, -3, 3), gy = clampf(in.gy, -3, 3);
  const float weightless = clampf(1 - sqrtf(gx * gx + gy * gy) / .22f, 0, 1);
  const float ax = gx * GRAVITY * dt, ay = gy * GRAVITY * dt;
  const bool push = in.touch && !setting_;
  const float cx = in.tx / CELL + 1, cy = in.ty / CELL + 1, R = 5.5f;
  const float cool = expf(-dt * 1.5f);
  // Lying flat there is no "down", so a slow swirl keeps the liquid alive.
  const float sw = weightless * 9 * dt, s1 = sinf(time_ * .23f), c1 = cosf(time_ * .31f);
  for (int i = 0; i < n_; i++) {
    float vx = vx_[i] + ax, vy = vy_[i] + ay;
    if (sw > 0) {
      const float rx = x_[i] - NX * (.5f + .25f * s1), ry = y_[i] - NY * (.5f + .25f * c1);
      const float q = sw / (4 + .12f * (rx * rx + ry * ry)) * 4;
      vx += -ry * q - rx * q * .25f; vy += rx * q - ry * q * .25f;
    }
    if (push) {
      const float dx = x_[i] - cx, dy = y_[i] - cy, d2 = dx * dx + dy * dy;
      if (d2 < R * R) {
        const float d = sqrtf(d2) + .01f, w = 1 - d / R;
        vx += (touchVx_ * 1.3f - vx) * w * .5f + dx / d * w * 4;
        vy += (touchVy_ * 1.3f - vy) * w * .5f + dy / d * w * 4;
        ht_[i] += w * .06f;
      }
    }
    const float sp2 = vx * vx + vy * vy;
    if (sp2 > MAX_SPEED * MAX_SPEED) {
      const float k = MAX_SPEED / sqrtf(sp2);
      vx *= k; vy *= k;
    }
    ht_[i] = ht_[i] * cool + (sp2 > 60 ? clampf(sp2 * .00003f, 0, .038f) : 0);
    if (ht_[i] > 1) ht_[i] = 1;
    vx_[i] = vx; vy_[i] = vy;
    x_[i] += vx * dt; y_[i] += vy * dt;
  }
}

HOT void Clock::separate() {
  // Counting sort into cells, then push overlapping neighbours apart.
  memset(first_, 0, sizeof first_);
  for (int i = 0; i < n_; i++) {
    const int c = at(clampi((int)x_[i], 0, NX - 1), clampi((int)y_[i], 0, NY - 1));
    cellOf_[i] = c; first_[c]++;
  }
  int sum = 0;
  for (int c = 0; c < NX * NY; c++) { sum += first_[c]; first_[c] = sum; }
  first_[NX * NY] = sum;
  for (int i = n_ - 1; i >= 0; i--) order_[--first_[cellOf_[i]]] = i;
  const float minD = 2 * RADIUS, minD2 = minD * minD;
  for (int i = 0; i < n_; i++) {
    const int i0 = clampi((int)(x_[i] - minD), 0, NX - 1), i1 = clampi((int)(x_[i] + minD), 0, NX - 1);
    const int j0 = clampi((int)(y_[i] - minD), 0, NY - 1), j1 = clampi((int)(y_[i] + minD), 0, NY - 1);
    for (int j = j0; j <= j1; j++)
      for (int k = first_[at(i0, j)], e = first_[at(i1, j) + 1]; k < e; k++) {
        const int o = order_[k];
        if (o <= i) continue;
        const float dx = x_[o] - x_[i], dy = y_[o] - y_[i], d2 = dx * dx + dy * dy;
        if (d2 >= minD2 || d2 < 1e-8f) continue;
        const float d = sqrtf(d2), s = .5f * (minD - d) / d;
        x_[i] -= dx * s; y_[i] -= dy * s; x_[o] += dx * s; y_[o] += dy * s;
        const float h = (ht_[o] - ht_[i]) * .02f;
        ht_[i] += h; ht_[o] -= h;
      }
  }
}

HOT void Clock::collide() {
  const float lo = 1 + RADIUS * .6f, hx = NX - 1 - RADIUS * .6f, hy = NY - 1 - RADIUS * .6f;
  const float cr = CORNER - RADIUS * .6f;
  for (int i = 0; i < n_; i++) {
    float x = x_[i], y = y_[i];
    if (!(x > -100 && x < 200 && y > -100 && y < 200)) { x = NX * .5f; y = 2; vx_[i] = vy_[i] = 0; }
    float nx, ny;
    const float s = sampleSdf(x, y, nx, ny), want = RADIUS * .6f;
    if (s < want) {
      const float l = sqrtf(nx * nx + ny * ny);
      if (l > 1e-4f) {
        nx /= l; ny /= l;
        float d = want - s;
        if (d > .7f) d = .7f;
        x += nx * d; y += ny * d;
        const float vn = vx_[i] * nx + vy_[i] * ny;
        if (vn < 0) { vx_[i] -= vn * nx; vy_[i] -= vn * ny; }
      } else y -= .3f;                       // exactly on a stroke's centre line
    }
    if (x < lo) { x = lo; if (vx_[i] < 0) vx_[i] = 0; }
    if (x > hx) { x = hx; if (vx_[i] > 0) vx_[i] = 0; }
    if (y < lo) { y = lo; if (vy_[i] < 0) vy_[i] = 0; }
    if (y > hy) { y = hy; if (vy_[i] > 0) vy_[i] = 0; }
    const float ex = x - clampf(x, 1 + CORNER, NX - 1 - CORNER), ey = y - clampf(y, 1 + CORNER, NY - 1 - CORNER);
    const float e2 = ex * ex + ey * ey;
    if (e2 > cr * cr) {
      const float e = sqrtf(e2), k = (e - cr) / e;
      x -= ex * k; y -= ey * k;
      const float vn = (vx_[i] * ex + vy_[i] * ey) / e;
      if (vn > 0) { vx_[i] -= vn * ex / e; vy_[i] -= vn * ey / e; }
    }
    x_[i] = x; y_[i] = y;
  }
}

HOT void Clock::toGrid() {
  constexpr int N = NX * NY;
  memset(u_, 0, sizeof u_); memset(v_, 0, sizeof v_);
  memset(wu_, 0, sizeof wu_); memset(wv_, 0, sizeof wv_);
  memset(rho_, 0, sizeof rho_);
  for (int c = 0; c < N; c++) type_[c] = open_[c];
  for (int p = 0; p < n_; p++) {
    const float x = x_[p], y = y_[p];
    const int cx = (int)x, cy = (int)y;
    if (open_[at(cx, cy)]) type_[at(cx, cy)] = 2;
    const float hx = x - .5f, hy = y - .5f;
    const int ix = (int)hx, iy = (int)hy;
    const float fx = hx - ix, fy = hy - iy, gx = x - cx, gy = y - cy;
    {  // horizontal velocity lives on vertical faces
      const int c = at(cx, iy);
      const float a = (1 - gx) * (1 - fy), b = gx * (1 - fy), d = (1 - gx) * fy, e = gx * fy, q = vx_[p];
      u_[c] += a * q; u_[c + 1] += b * q; u_[c + NX] += d * q; u_[c + NX + 1] += e * q;
      wu_[c] += a; wu_[c + 1] += b; wu_[c + NX] += d; wu_[c + NX + 1] += e;
    }
    {
      const int c = at(ix, cy);
      const float a = (1 - fx) * (1 - gy), b = fx * (1 - gy), d = (1 - fx) * gy, e = fx * gy, q = vy_[p];
      v_[c] += a * q; v_[c + 1] += b * q; v_[c + NX] += d * q; v_[c + NX + 1] += e * q;
      wv_[c] += a; wv_[c + 1] += b; wv_[c + NX] += d; wv_[c + NX + 1] += e;
    }
    {
      const int c = at(ix, iy);
      rho_[c] += (1 - fx) * (1 - fy); rho_[c + 1] += fx * (1 - fy);
      rho_[c + NX] += (1 - fx) * fy; rho_[c + NX + 1] += fx * fy;
    }
  }
  for (int c = 0; c < N; c++) {
    if (wu_[c] > 0) u_[c] /= wu_[c];
    if (wv_[c] > 0) v_[c] /= wv_[c];
  }
  for (int j = 0; j < NY; j++)
    for (int i = 0; i < NX; i++) {
      const int c = at(i, j);
      if (!open_[c] || (i > 0 && !open_[c - 1])) u_[c] = 0;
      if (!open_[c] || (j > 0 && !open_[c - NX])) v_[c] = 0;
    }
  if (rest_ == 0) {
    // Density of a settled hexagonal packing at this particle radius.
    rest_ = 1.0f / (2 * RADIUS * 2 * RADIUS * .87f);
  }
  memcpy(pu_, u_, sizeof u_); memcpy(pv_, v_, sizeof v_);
}

HOT void Clock::solve() {
  int m = 0;
  for (int j = 1; j < NY - 1; j++)
    for (int i = 1; i < NX - 1; i++)
      if (type_[at(i, j)] == 2) active_[m++] = at(i, j);
  static const float inv[5] = {0, 1, .5f, 1 / 3.0f, .25f};
  for (int it = 0; it < PRESSURE_STEPS; it++)
    for (int k = 0; k < m; k++) {
      const int c = active_[k];
      const int l = open_[c - 1], r = open_[c + 1], t = open_[c - NX], b = open_[c + NX];
      const int s = l + r + t + b;
      if (!s) continue;
      float div = u_[c + 1] - u_[c] + v_[c + NX] - v_[c];
      const float over = rho_[c] - rest_;
      if (over > 0) div -= over * 1.6f;      // crowded cells push outwards
      const float p = -div * inv[s] * OVERRELAX;
      if (l) u_[c] -= p;
      if (r) u_[c + 1] += p;
      if (t) v_[c] -= p;
      if (b) v_[c + NX] += p;
    }
}

HOT void Clock::fromGrid() {
  for (int p = 0; p < n_; p++) {
    const float x = x_[p], y = y_[p];
    const int cx = (int)x, cy = (int)y;
    const float hx = x - .5f, hy = y - .5f;
    const int ix = (int)hx, iy = (int)hy;
    const float fx = hx - ix, fy = hy - iy, gx = x - cx, gy = y - cy;
    for (int axis = 0; axis < 2; axis++) {
      const int c = axis ? at(ix, cy) : at(cx, iy);
      const float s = axis ? fx : gx, t = axis ? gy : fy;
      const float *g = axis ? v_ : u_, *o = axis ? pv_ : pu_, *w = axis ? wv_ : wu_;
      const float a = w[c] > 0 ? (1 - s) * (1 - t) : 0, b = w[c + 1] > 0 ? s * (1 - t) : 0;
      const float d = w[c + NX] > 0 ? (1 - s) * t : 0, e = w[c + NX + 1] > 0 ? s * t : 0;
      const float sum = a + b + d + e;
      if (sum <= 0) continue;
      const float q = 1 / sum;
      const float now = (a * g[c] + b * g[c + 1] + d * g[c + NX] + e * g[c + NX + 1]) * q;
      const float was = (a * o[c] + b * o[c + 1] + d * o[c + NX] + e * o[c + NX + 1]) * q;
      float &vel = axis ? vy_[p] : vx_[p];
      vel = (1 - FLIP) * now + FLIP * (vel + now - was);
    }
  }
}

// ---- Drawable fields ------------------------------------------------------------
HOT void Clock::publish(Frame &f) {
  memset(acc_, 0, sizeof acc_); memset(accH_, 0, sizeof accH_);
  static float wave[64];
  if (wave[16] == 0) for (int i = 0; i < 64; i++) wave[i] = sinf(i * 6.2831853f / 64);
  const int ph1 = (int)(time_ * 9.2f), ph2 = 64000000 - (int)(time_ * 7.1f);
  for (int p = 0; p < n_; p++) {
    const float fx = (x_[p] - 1) * 2, fy = (y_[p] - 1) * 2;
    const int bi = (int)fx - 1, bj = (int)fy - 1;
    // Slow moving light under a calm surface.
    const float shimmer = .10f + .07f * wave[((int)(x_[p] * 3.4f) + ph1) & 63] * wave[((int)(y_[p] * 2.8f) + ph2) & 63];
    const uint32_t h = (uint32_t)(clampf(ht_[p] + shimmer, 0, 1) * 256);
    // Fixed point from here (4096 = 1): weight is (1 - r^2 / 5)^2 over 4x4 nodes.
    int qx[4];
    for (int i = 0; i < 4; i++) { const float dx = fx - (bi + i); qx[i] = 4096 - (int)(dx * dx * 819.2f); }
    const int i0 = bi < 0 ? -bi : 0, i1 = bi + 4 > MX ? MX - bi : 4;
    for (int j = 0; j < 4; j++) {
      const int nj = bj + j;
      if (nj < 0 || nj >= MY) continue;
      const float dy = fy - nj;
      const int qy = (int)(dy * dy * 819.2f);
      uint16_t *A = acc_ + nd(bi, nj), *B = accH_ + nd(bi, nj);
      for (int i = i0; i < i1; i++) {
        const int q = qx[i] - qy;
        if (q <= 0 || A[i] > 60000) continue;  // past 14 particles deep the colour is solid
        const uint32_t w = (uint32_t)(q * q) >> 12;
        A[i] += w; B[i] += w * h >> 8;
      }
    }
  }
  // Carry the liquid a little way under the digits so no dark gap shows at the edge:
  // each node near a stroke copies the liquid found just outside it.
  for (int j = 0; j < MY; j++)
    for (int i = 0; i < MX; i++) {
      const int c = nd(i, j);
      const float s = sdf_[c] * (1 / 256.0f);
      if (s > .6f || s < -1) continue;
      float nx, ny;
      sampleSdf(1 + i * .5f, 1 + j * .5f, nx, ny);
      const float l = sqrtf(nx * nx + ny * ny);
      if (l < 1e-4f) continue;
      const float k = (.95f - s) * 2 / l;
      const float fx = clampf(i + nx * k, 0, MX - 1.001f), fy = clampf(j + ny * k, 0, MY - 1.001f);
      const int a = (int)fx, b = (int)fy, o = nd(a, b);
      const float tx = fx - a, ty = fy - b;
      const float w0 = (1 - tx) * (1 - ty), w1 = tx * (1 - ty), w2 = (1 - tx) * ty, w3 = tx * ty;
      const float v = acc_[o] * w0 + acc_[o + 1] * w1 + acc_[o + MX] * w2 + acc_[o + MX + 1] * w3;
      if (v <= acc_[c]) continue;
      accH_[c] = (uint16_t)(accH_[o] * w0 + accH_[o + 1] * w1 + accH_[o + MX] * w2 + accH_[o + MX + 1] * w3);
      acc_[c] = (uint16_t)v;
    }
  // Same at the screen edge, then fade out the rounded corners.
  for (int i = 0; i < MX; i++) {
    acc_[nd(i, 0)] = acc_[nd(i, 1)]; accH_[nd(i, 0)] = accH_[nd(i, 1)];
    acc_[nd(i, MY - 1)] = acc_[nd(i, MY - 2)]; accH_[nd(i, MY - 1)] = accH_[nd(i, MY - 2)];
  }
  for (int j = 0; j < MY; j++) {
    acc_[nd(0, j)] = acc_[nd(1, j)]; accH_[nd(0, j)] = accH_[nd(1, j)];
    acc_[nd(MX - 1, j)] = acc_[nd(MX - 2, j)]; accH_[nd(MX - 1, j)] = accH_[nd(MX - 2, j)];
  }
  const int cn = (int)(CORNER * 2);
  for (int j = 0; j < cn; j++)
    for (int i = 0; i < cn; i++) {
      const float dx = cn - i, dy = cn - j, k = clampf(cn + .5f - sqrtf(dx * dx + dy * dy), 0, 1);
      for (int c : {nd(i, j), nd(MX - 1 - i, j), nd(i, MY - 1 - j), nd(MX - 1 - i, MY - 1 - j)}) {
        acc_[c] = (uint16_t)(acc_[c] * k); accH_[c] = (uint16_t)(accH_[c] * k);
      }
    }
  for (int c = 0; c < MX * MY; c++) {
    // Capped so that the renderer's dither can never run off its tables.
    const uint32_t a = acc_[c];
    if (a > 16) {
      const uint32_t h = accH_[c] * 247u / a;
      f.dens[c] = a >= 10200 ? 251 : (uint8_t)(a * 252 / 10240);
      f.heat[c] = h > 247 ? 247 : (uint8_t)h;
    } else f.dens[c] = f.heat[c] = 0;
    f.sdf[c] = (int8_t)clampi(sdf_[c] / 8, -125, 125);
  }
  f.digitGlow = (uint8_t)(clampf(glow_, 0, 1) * 255);
  f.palette = palette_;
  f.warn = low_ ? (uint8_t)(120 + 100 * sinf(time_ * 3)) : 0;
}

// ---- Renderer -------------------------------------------------------------------
struct Rgb { float r, g, b; };
static Rgb mix(Rgb a, Rgb b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
static Rgb scale(Rgb a, float k) { return {a.r * k, a.g * k, a.b * k}; }
static Rgb hex(uint32_t c) { return {(float)(c >> 16 & 255), (float)(c >> 8 & 255), (float)(c & 255)}; }
static uint16_t pack(Rgb c) {
  const int r = clampi((int)(c.r + .5f), 0, 255), g = clampi((int)(c.g + .5f), 0, 255), b = clampi((int)(c.b + .5f), 0, 255);
  return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
}

static inline uint16_t swap(uint16_t c) { return (uint16_t)(c << 8 | c >> 8); }

// Calm, warm, hot, hottest, surface line.
static const uint32_t COLOURS[PALETTES][5] = {
    {0x1B0F8C, 0xC01E8E, 0xFF6A2B, 0xFFE9B0, 0xFF5FC4},   // plasma
    {0x003C78, 0x00A0C8, 0x4FF0D0, 0xF0FFFF, 0x58E6FF},   // lagoon
    {0x6E0A00, 0xE03000, 0xFFA010, 0xFFF6C8, 0xFF7A1E},   // lava
    {0x06502E, 0x12B85A, 0xB6F03C, 0xFFFFE0, 0x5CFFA0},   // aurora
    {0x2A2F3C, 0x7C8798, 0xD5DEEA, 0xFFFFFF, 0xE6EEFA},   // mercury
};

void Renderer::begin() { current_ = glow_ = -1; }

void Renderer::usePalette(int p) {
  current_ = p; glow_ = -1;
  const uint32_t *c = COLOURS[p];
  for (int h = 0; h < 32; h++) {
    const float t = h / 31.0f * 3;
    const int k = t >= 3 ? 2 : (int)t;
    const Rgb body = mix(hex(c[k]), hex(c[k + 1]), t - k);
    const Rgb line = mix(hex(c[4]), hex(c[3]), h / 31.0f);
    for (int d = 0; d < 64; d++) {
      const float x = d / 63.0f;                       // 0 empty .. 1 packed
      const float halo = clampf(x / .20f, 0, 1);
      const float in = clampf((x - .20f) / .05f, 0, 1);
      const float rim = clampf(1 - fabsf(x - .27f) / .10f, 0, 1);
      Rgb o = scale(body, halo * halo * .22f);
      o = mix(o, scale(body, .78f + .22f * x), in);
      o = mix(o, line, rim * in * .85f);
      lut_[h * 64 + d] = swap(pack(o));
    }
    for (int d = 0; d < 64; d++) {                     // half pixels from the digit's edge
      const float x = d * .5f;
      // Lit glass: a white edge whose light falls off towards a dark core, which
      // keeps most of each digit's pixels dim and so limits OLED wear.
      const float edge = clampf(1.3f - fabsf(x - 1.8f) / 1.8f, 0, 1), fall = expf(-x / 5.5f);
      Rgb o = mix(scale(mix(hex(c[4]), hex(c[1]), .4f), .20f), scale(line, .95f), fall);
      o = mix(o, hex(0xFFFFFF), edge);
      digit_[h * 64 + d] = pack(o);
    }
  }
}

static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

static inline uint16_t blend(uint16_t a, uint16_t b, int t) {   // t 0..32 towards b
  uint32_t x = (a | (uint32_t)a << 16) & 0x07E0F81F, y = (b | (uint32_t)b << 16) & 0x07E0F81F;
  x = (x + ((y - x) * t >> 5)) & 0x07E0F81F;
  return (uint16_t)(x | x >> 16);
}

HOT void Renderer::strip(const Frame &f, int y0, int rows, uint16_t *out) {
  if (f.palette != current_) usePalette(f.palette);
  if (f.digitGlow != glow_) {
    glow_ = f.digitGlow;
    for (int i = 0; i < 32 * 64; i++) lit_[i] = swap(blend(0, digit_[i], glow_ * 33 >> 8));
  }
  // Heat and density travel together in one word, heat in the top half, each
  // scaled by 16. One addition then steps both across a pixel.
  static uint32_t dither[4][4];
  if (!dither[0][1])
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) dither[y][x] = (uint32_t)BAYER[y][x] << 19 | BAYER[y][x] << 2;
#define TEXEL(v) lut_[((v) >> 17 & 0x7C0) | ((v) >> 6 & 63)]
  for (int by = 0; by < rows; by += NODE) {
    const int j = (y0 + by) / NODE;
    const uint8_t *D = f.dens + j * MX, *H = f.heat + j * MX;
    const int8_t *S = f.sdf + j * MX;
    uint32_t left0 = 0, left1 = 0;                      // packed node values, reused as the next left edge
    for (int i = 0; i < MX - 1; i++) {
      uint16_t *o = out + by * SCREEN_W + i * NODE;
      if (i == 0) { left0 = (uint32_t)H[0] << 16 | D[0]; left1 = (uint32_t)H[MX] << 16 | D[MX]; }
      const uint32_t a = left0, b = left1;
      const uint32_t c = (uint32_t)H[i + 1] << 16 | D[i + 1], d = (uint32_t)H[i + MX + 1] << 16 | D[i + MX + 1];
      left0 = c; left1 = d;
      const int s00 = S[i], s10 = S[i + 1], s01 = S[i + MX], s11 = S[i + MX + 1];
      uint32_t l = a * 4, rr = c * 4;                   // row edges, scaled by 4
      if (s00 >= 4 && s10 >= 4 && s01 >= 4 && s11 >= 4) {
        if (!((a | b | c | d) & 0xFFFF)) {
          for (int y = 0; y < NODE; y++, o += SCREEN_W) { ((uint32_t *)o)[0] = 0; ((uint32_t *)o)[1] = 0; }
          continue;
        }
        for (int y = 0; y < NODE; y++, o += SCREEN_W, l += b - a, rr += d - c) {
          const uint32_t *n = dither[y], st = rr - l;
          uint32_t v = l * 4, t = v + n[0];
          uint32_t w = TEXEL(t);
          v += st; t = v + n[1]; w |= (uint32_t)TEXEL(t) << 16;
          ((uint32_t *)o)[0] = w;
          v += st; t = v + n[2]; w = TEXEL(t);
          v += st; t = v + n[3]; w |= (uint32_t)TEXEL(t) << 16;
          ((uint32_t *)o)[1] = w;
        }
        continue;
      }
      if (s00 <= -4 && s10 <= -4 && s01 <= -4 && s11 <= -4) {   // wholly inside a digit
        for (int y = 0; y < NODE; y++, o += SCREEN_W, l += b - a, rr += d - c) {
          const int sl = s00 * (4 - y) + s01 * y, sr = s10 * (4 - y) + s11 * y;
          uint32_t v = l * 4;
          int k = 16 - 4 * sl;                          // k / 32 is the depth in half pixels
          for (int x = 0; x < NODE; x++, v += rr - l, k += sl - sr) o[x] = lit_[((v + dither[y][x]) >> 17 & 0x7C0) | k >> 5];
        }
        continue;
      }
      for (int y = 0; y < NODE; y++, o += SCREEN_W, l += b - a, rr += d - c) {
        const int sl = s00 * (4 - y) + s01 * y, sr = s10 * (4 - y) + s11 * y;
        int s = sl * 4;
        uint32_t v = l * 4;
        for (int x = 0; x < NODE; x++, v += rr - l, s += sr - sl) {
          const uint32_t t = v + dither[y][x];
          if (s >= 32) { o[x] = TEXEL(t); continue; }
          int k = (16 - s) >> 5;                        // half pixels inside the digit
          k = k < 0 ? 0 : k > 63 ? 63 : k;
          const uint16_t in = lit_[(t >> 17 & 0x7C0) | k];
          o[x] = s <= -32 ? in : swap(blend(swap(in), swap(TEXEL(t)), (s + 32) >> 1));   // antialiased edge
        }
      }
    }
  }
#undef TEXEL
  if (f.warn && y0 < 16) {
    const uint16_t c = pack({(float)f.warn, 20, 10});
    for (int y = 6; y < 12; y++)
      if (y >= y0 && y < y0 + rows)
        for (int x = SCREEN_W / 2 - 14; x < SCREEN_W / 2 + 14; x++) out[(y - y0) * SCREEN_W + x] = swap(c);
  }
}

}  // namespace liquid
