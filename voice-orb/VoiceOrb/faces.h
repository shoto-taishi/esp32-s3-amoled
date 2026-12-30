// The other looks of the orb: a red camera eye, a pixel pet and a hologram of a baby's head. Plain C++.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace ui {

enum class Mode;

// Both draw into a square around the orb's centre, with 10 bits a channel like the orb itself.
class Eye {
 public:
  static constexpr int REACH = 118;             // pixels from the centre
  void frame(Mode m, float level, float dt);
  void row(int dy, const uint32_t *lut, int half, uint32_t *acc) const;    // lut and acc start `half` left of the centre

 private:
  static constexpr int FAR = REACH * 4 + 8;     // quarter pixels, as in the table
  float t_ = 0, power_ = 0, wide_ = 0, pupil_ = 0, sweep_ = 0, ear_ = 0, turn_ = 0;
  uint32_t base_[FAR];                          // by distance from the centre
  float hotAt_[FAR], dotAt_[FAR], deep_[FAR], line_[FAR], edge_[FAR];      // what base_ is mixed from
  float exp_[513];                              // e to the power of -i/64, for speed
  uint8_t band_[FAR], much_[FAR];               // the parts that also depend on the angle
  uint8_t around_[4][1024];
  uint32_t tint_[4][256];
  bool ready_ = false;
};

class Pet {
 public:
  static constexpr int GW = 40, GH = 36, PX = 7;
  static constexpr int WIDE = GW * PX, TALL = GH * PX;
  struct Rgb { float r, g, b; };
  void frame(Mode m, float level, Rgb glow, float dt);
  void row(int y, uint32_t *acc) const;         // y from its top, acc from its left edge
  uint32_t key(int y0, int rows) const;         // tells whether these rows changed; never 0
  bool asleep() const { return asleep_; }

 private:
  void dot(int x, int y, char c);
  void half(const char *const *rows, int n, int y);                          // mirrored around the middle
  void whole(const char *const *rows, int n, int x, int y, bool flip = false);
  float t_ = 0, since_ = 0, blink_ = 2, glance_ = 4, twitch_ = 6, mouth_ = 0;
  int look_ = 0;
  uint32_t dice_ = 1;
  float chance() { dice_ = dice_ * 1664525 + 1013904223; return (dice_ >> 8 & 0xFFFF) / 65536.0f; }
  bool asleep_ = false;
  int last_ = -1;
  uint32_t ink_[128];
  uint32_t cell_[GH][GW];
};

// Pictures of a 3D head, seen from nine sides, with other eyes and mouths to lay over them. What
// is between two sides is made by bending both pictures towards each other. See host/hologram/.
struct HeadRect { int x, y, w, h; };
struct Head {                                   // a head, as host/hologram/pack.py writes it
  HeadRect eyes, mouth;                            // the parts that a face changes
  const int8_t *moves;                          // for each side: how far each point goes for the next one
  int step;                                     // numbers per side in moves
  const uint8_t *data; uint32_t size;
};
extern const Head BABY, GORILLA;
class Ghost {
 public:
  static constexpr int FW = 192, FH = 244, SIDES = 9, WIDE = 220, TALL = 262, PAD = (WIDE - FW) / 2;
  explicit Ghost(const Head &h);
  ~Ghost();
  const Head &head;
  void frame(Mode m, float level, float dt);
  void row(int y, uint32_t *acc) const;         // y from its top, acc from its left edge
  bool ready() const { return all_; }

 private:
  enum { EYES = 4, MOUTHS = 4, MOTES = 16 };    // half shut, shut, up, worried; three times more open, sad
  struct Side { uint8_t *whole, *eyes[EYES], *mouth[MOUTHS]; };
  void lay(int k);                              // puts the present face into work_[k]
  uint8_t *all_ = nullptr;
  Side side_[SIDES];
  uint8_t *work_[2], *base_;           // two sides with their face on; the ring below
  int8_t *move_[2];                             // how far each point goes for the next side, in eighths of a pixel
  int at_[2] = {-1, -1};
  float t_ = 0, since_ = 0, pos_ = 4, blink_ = 2, shut_ = 0, stare_ = 0, open_ = 0, sad_ = 0, glitch_ = .6f, hear_ = 0;
  int last_ = -1, eyes_ = 2;
  float tint_[3] = {60, 170, 255};
  uint32_t dice_ = 7;
  float chance() { dice_ = dice_ * 1664525 + 1013904223; return (dice_ >> 8 & 0xFFFF) / 65536.0f; }
  int mix_ = 0;
  uint32_t lut_[3][256];                        // a dark line, a plain one, and one in the band of light
  uint8_t line_[TALL];
  int8_t slip_[TALL];
  struct Mote { float x, y, up; uint8_t v; } mote_[MOTES];
};

}  // namespace ui
