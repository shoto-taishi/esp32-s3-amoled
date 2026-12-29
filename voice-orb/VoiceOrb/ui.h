// Draws the orb, captions, volume and setup codes. Plain C++.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

struct Font;

namespace ui {

constexpr int W = 368, H = 448;
enum class Mode { Idle, Waiting, Listening, Thinking, Speaking, Trouble, Setup };

struct View {
  Mode mode = Mode::Idle;
  float level = 0;              // 0..1, loudness of the mic or the voice
  std::string caption;          // under the orb, or under the code during setup
  std::string note;             // small line at the bottom
  int volume = -1;              // 0..100 while it is being changed
  int battery = -1;             // percent, in the upper right corner; -1 hides it
  bool charging = false;
  bool full = false;            // on USB with nothing left to charge
  bool ring = false;            // shows the battery as a ring around the orb
  std::vector<uint8_t> code;    // setup: QR modules, size * size
  int codeSize = 0;
};

class Screen {
 public:
  static constexpr int BOX = 300;                       // orb area
  static constexpr size_t LUT_BYTES = BOX * BOX * 4;
  void begin(uint32_t *lut);
  void frame(const View &v, float dt);                  // once per frame
  void strip(int y0, int rows, uint16_t *out) const;    // then every strip, bytes swapped for the panel

 private:
  struct Rgb { float r, g, b; };
  struct Look { Rgb c[3]; float radius, wobble, speed, react; };
  struct Placed { int x, y; const Font *font; const void *glyph; uint8_t alpha; };
  static Look look(Mode m);
  int layout(const std::string &s, const Font &f, int top, int maxLines, uint8_t alpha, bool draw, int step = 0);
  bool showsBattery() const { return v_.battery >= 0 && v_.mode != Mode::Setup; }
  void orbRow(int y, uint32_t *acc) const;

  uint32_t *lut_ = nullptr;
  Look now_;
  float t_ = 0, level_ = 0, fade_ = 1;
  int16_t radius_[3][1024];
  uint32_t glow_[3][1024];
  float body_[1024], rim_[1024];
  void ringRow(int y, uint32_t *acc) const;
  float reach_ = 0, ring_ = 0, fill_ = 0;
  int batteryX_ = 0;
  std::string caption_;
  std::vector<Placed> text_;
  View v_;
};

bool canDraw(const std::string &s);                     // false for scripts the font lacks

}  // namespace ui
