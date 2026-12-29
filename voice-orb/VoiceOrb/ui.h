// Draws the orb, captions, volume and setup codes. Plain C++.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

struct Font;

namespace ui {

constexpr int W = 368, H = 448;
enum class Mode { Idle, Waiting, Listening, Thinking, Speaking, Trouble, Setup };

// The pages beside the orb.
constexpr int MENU_TOP = 78, MENU_ROW = 76, LIST_ROW = 70, MENU_X = 18;
constexpr int DIAL_UP = 84, DIAL_KEY = 78, DIAL_DOWN = 252, DIAL_SAVE = 348;
struct Menu {
  enum Page { None, Settings, List, Dial, Story } page = None;
  struct Row { std::string name, small; bool checked, pressed; };
  std::string title, foot;
  std::vector<Row> rows;
  float scroll = 0;
  int hour = 0, minute = 0, key = -1;
  // The history. The texts belong to the caller; a new version is laid out again.
  struct Talk { const char *text; size_t size; std::string small; bool mine; };
  const std::vector<Talk> *story = nullptr;
  uint32_t version = 0;
};

struct View {
  Mode mode = Mode::Idle;
  float level = 0;              // 0..1, loudness of the mic or the voice
  std::string caption;          // under the orb, or under the code during setup
  std::string note;             // small line at the bottom
  std::string time;             // in the upper left corner; empty hides it
  int volume = -1;              // 0..100 while it is being changed
  int battery = -1;             // percent, in the upper right corner; -1 hides it
  bool charging = false;
  bool full = false;            // on USB with nothing left to charge
  bool ring = false;            // shows the battery as a ring around the orb
  std::vector<uint8_t> code;    // setup: QR modules, size * size
  int codeSize = 0;
  Menu menu;
};

class Screen {
 public:
  static constexpr int BOX = 300;                       // orb area
  static constexpr size_t LUT_BYTES = BOX * BOX * 4;
  void begin(uint32_t *lut);
  void frame(const View &v, float dt);                  // once per frame
  int storyHeight() const { return storyHigh_; }
  void strip(int y0, int rows, uint16_t *out) const;    // then every strip, bytes swapped for the panel

 private:
  struct Rgb { float r, g, b; };
  struct Look { Rgb c[3]; float radius, wobble, speed, react; };
  struct Placed { int x, y; const Font *font; const void *glyph; uint8_t alpha; int16_t clip = 0; uint8_t scale = 1; };
  static Look look(Mode m);
  int layout(const std::string &s, const Font &f, int top, int maxLines, uint8_t alpha, bool draw, int step = 0);
  bool showsBattery() const { return v_.battery >= 0 && v_.mode != Mode::Setup; }
  void left(const std::string &s, const Font &f, int x, int baseline, int right, uint8_t alpha, int clip);
  static int width(const std::string &s, const Font &f);
  void menuText();
  void storyText();
  struct Wrapped { size_t a, b; int w; };
  static std::vector<Wrapped> wrap(const std::string &s, const Font &f, int most);
  struct Said { const char *text; size_t size; int y; bool small, mine; };
  std::vector<Said> said_;
  uint32_t saidVersion_ = 0;
  int storyHigh_ = 0;
  void menuRow(int y, uint16_t *line) const;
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
