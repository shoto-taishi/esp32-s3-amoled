// Liquid Clock core: fluid simulation, digit shapes, gestures and renderer.
// Plain C++ with no Arduino dependency, so the same file runs on the board,
// in the desktop tests and in the browser preview.
#pragma once
#include <stdint.h>

namespace liquid {

constexpr int SCREEN_W = 368, SCREEN_H = 448;
constexpr int CELL = 8;                               // pixels per simulation cell
constexpr int NX = SCREEN_W / CELL + 2;               // one solid cell on each side
constexpr int NY = SCREEN_H / CELL + 2;
constexpr int NODE = 4;                               // pixels per render node
constexpr int MX = SCREEN_W / NODE + 1;
constexpr int MY = SCREEN_H / NODE + 1;
constexpr int MAX_PARTICLES = 1900;
constexpr int PALETTES = 5;

struct Input {
  float gx = 0, gy = 1;      // acceleration the liquid feels, in g; +x right, +y down
  bool touch = false;
  float tx = 0, ty = 0;      // pixels
};

// Everything the renderer needs for one picture.
struct Frame {
  uint8_t dens[MX * MY];
  uint8_t heat[MX * MY];
  int8_t sdf[MX * MY];       // distance to the digits in quarter pixels, negative inside
  uint8_t digitGlow;         // 0..255
  uint8_t palette;
  uint8_t warn;              // low battery marker brightness
};

class Clock {
 public:
  // scratch holds SCRATCH values used only while digits change; slow memory is fine.
  static constexpr int SCRATCH = 2 * MX * MY;
  void begin(int hour, int minute, bool use24h, int palette, int16_t *scratch);
  void setTime(int hour, int minute);       // ignored while the user is setting the time
  void step(float dt, const Input &in);
  void publish(Frame &f);                   // copy the drawable state out

  bool setting() const { return setting_; }
  bool takeTimeSet(int &h, int &m);         // true once after the user saves a time
  bool takePrefsChanged();                  // palette or 12/24 h changed
  int palette() const { return palette_; }
  bool use24h() const { return use24_; }
  void nextPalette();
  void toggleSetting();
  void setLowBattery(bool v) { low_ = v; }
  int particles() const { return n_; }

  // Exposed for tests.
  const float *px() const { return x_; }
  const float *py() const { return y_; }
  float sdfAt(float x, float y) const { float a, b; return sampleSdf(x, y, a, b); }

 private:
  void spawn();
  void showDigits(bool animate);
  void buildTarget();
  void rebuildSolids();
  void morph(float dt);
  void gestures(float dt, const Input &in);
  void integrate(float dt, const Input &in);
  void separate();
  void collide();
  void toGrid();
  void solve();
  void fromGrid();
  float sampleSdf(float x, float y, float &nx, float &ny) const;

  int n_ = 0;
  float x_[MAX_PARTICLES], y_[MAX_PARTICLES], vx_[MAX_PARTICLES], vy_[MAX_PARTICLES], ht_[MAX_PARTICLES];
  float u_[NX * NY], v_[NX * NY], pu_[NX * NY], pv_[NX * NY], wu_[NX * NY], wv_[NX * NY];
  float rho_[NX * NY];
  uint8_t type_[NX * NY];                   // 0 solid, 1 air, 2 liquid
  uint8_t open_[NX * NY];                   // 1 = not solid
  uint16_t first_[NX * NY + 1], order_[MAX_PARTICLES], cellOf_[MAX_PARTICLES];
  uint16_t active_[NX * NY];
  float rest_ = 0;

  int16_t sdf_[MX * MY];                    // distance to the digits, 1/256 cell
  int16_t *from_ = nullptr, *to_ = nullptr;
  uint16_t acc_[MX * MY], accH_[MX * MY];   // 4096 = 1
  float morphT_ = 1;
  int shown_[4] = {-1, -1, -1, -1};

  int hour_ = 0, minute_ = 0, palette_ = 0;
  bool use24_ = true, low_ = false;
  float time_ = 0, glow_ = 1;

  bool setting_ = false, saved_ = false, prefs_ = false;
  float idle_ = 0;
  bool down_ = false, moved_ = false, held_ = false, adjusted_ = false;
  float downX_ = 0, downY_ = 0, lastX_ = 0, lastY_ = 0, downT_ = 0, sinceTap_ = 9;
  float tapX_ = 0, tapY_ = 0, dragAcc_ = 0, touchVx_ = 0, touchVy_ = 0;
};

// Draws `rows` lines starting at y0 into big-endian RGB565. y0 and rows are multiples of 4.
class Renderer {
 public:
  void begin();
  void strip(const Frame &f, int y0, int rows, uint16_t *out);

 private:
  void usePalette(int p);
  int current_ = -1, glow_ = -1;
  uint16_t lut_[32 * 64];                   // [heat][density], byte swapped for the display
  uint16_t digit_[32 * 64];                 // [heat][depth], native order
  uint16_t lit_[32 * 64];                   // digit_ at the current brightness, byte swapped
};

}  // namespace liquid
