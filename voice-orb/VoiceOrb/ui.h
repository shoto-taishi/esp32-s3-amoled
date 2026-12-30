// Draws the orb, captions, volume and setup codes. Plain C++.
#pragma once
#include <stdint.h>
#include <memory>
#include <string>
#include <vector>

#include "faces.h"

struct Font;

namespace ui {

constexpr int W = 368, H = 448;
enum class Mode { Idle, Waiting, Listening, Thinking, Speaking, Trouble, Setup };

// The pages beside the orb.
constexpr int MENU_TOP = 78, MENU_ROW = 76, LIST_ROW = 70, MENU_X = 18;
constexpr int DIAL_UP = 84, DIAL_KEY = 78, DIAL_DOWN = 252, DIAL_SAVE = 348, INFO_LINE = 24;
struct Menu {
  enum Page { None, Settings, List, Dial, Story, Info } page = None;
  struct Row { std::string name, small; bool checked, pressed; };
  std::string title, foot;
  std::vector<Row> rows;
  float scroll = 0;
  int hour = 0, minute = 0, key = -1;
  // The history. The texts belong to the caller; a new version is laid out again.
  struct Talk { const char *text; size_t size; std::string small; bool mine; };
  const std::vector<Talk> *story = nullptr;
  uint32_t version = 0;
  // Info: either a table, or a few words with a button and perhaps a progress bar.
  struct Line { std::string name, value; };
  std::vector<Line> lines;
  std::string big, button;
  float progress = -1;          // 0..1
};

enum class Face { Orb, Eye, Pet, Ghost };       // the looks to choose from

struct View {
  Face face = Face::Orb;
  Mode mode = Mode::Idle;
  float level = 0;              // 0..1, loudness of the mic or the voice
  std::string caption;          // under the orb, or under the code during setup
  std::string note;             // small line at the bottom
  std::string time;             // in the upper left corner; empty hides it
  std::string cost, context;    // below the time and below the battery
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
  // Then for each strip of ROWS rows, once: does it differ from the last frame, and between which columns?
  static constexpr int ROWS = 16;
  bool damage(int strip, int &x0, int &x1);
  void redraw() { fresh_ = false; }                     // the panel forgot everything
  void strip(int y0, int rows, uint16_t *out, int x0 = 0, int x1 = W) const;     // bytes swapped for the panel

 private:
  struct Rgb { float r, g, b; };
  struct Look { Rgb c[3]; float radius, wobble, speed, react; };
  struct Placed { int x, y; const Font *font; const void *glyph; uint8_t alpha; int16_t clip = 0; uint8_t scale = 1; };
  static Look look(Mode m, Face f = Face::Orb);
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
  void infoText();

  uint32_t *lut_ = nullptr;
  Look now_;
  float t_ = 0, level_ = 0, fade_ = 1;
  static constexpr int STRIPS = (H + ROWS - 1) / ROWS, RINGS = 1152, MID = 640;     // distances from a ring, in quarter pixels
  void damageKeys();
  bool fresh_ = false;
  uint32_t key_[STRIPS] = {}, shown_[STRIPS] = {};      // what a strip holds besides the orb
  uint32_t still_[STRIPS] = {}, shownStill_[STRIPS] = {};       // the pet moves in steps: the same number means the same picture
  std::unique_ptr<Eye> eye_;                            // only the look in use takes memory
  std::unique_ptr<Pet> pet_;
  std::unique_ptr<Ghost> ghost_;
  int16_t half_[STRIPS] = {}, shownHalf_[STRIPS] = {};  // how far the orb reaches to each side
  int16_t radius_[1024][4];                             // of the three rings, in each direction
  uint32_t glow_[3][RINGS];
  Rgb glowOf_[3] = {{-1, 0, 0}, {-1, 0, 0}, {-1, 0, 0}};
  float body_[RINGS], rim_[RINGS], sin_[1024];
  struct Channels { uint16_t r[784], g[784], b[784]; } plain_, turned_;     // a sum, clamped and in its place; turned: bytes swapped
  bool orbOnly(int y0, int rows, int x0, int x1) const;
  void orbLine(int y, uint16_t *line, int x0, int x1) const;
  void ringRow(int y, uint32_t *acc) const;
  float reach_ = 0, ring_ = 0, fill_ = 0;
  int batteryX_ = 0;
  std::string caption_;
  std::vector<Placed> text_;
  View v_;
};

bool canDraw(const std::string &s);                     // false for scripts the font lacks

}  // namespace ui
