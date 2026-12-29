// The pages beside the orb: settings with drop-down lists, the clock, and the history.
// What is on them, and how they react to a finger. Plain C++.
#pragma once
#include "openrouter.h"
#include "ui.h"

class Picker {
 public:
  enum Kind { LiveVoice, Chat, Voice, ChineseVoice, MODELS, Clock = MODELS, Keep, Style, KINDS };
  enum Page { Closed, Menu, List, Dial, Story, Updates, Speed, Networks, Password };
  enum Event { Nothing, Changed, SetTime, Clear, Look, Install, Join, Setup };     // Look: is there an update?
  struct Option { const char *name, *about, *model, *voice; bool sure; };   // sure: always offered
  static const std::vector<Option> &options(int kind);
  struct {                                      // the caller keeps this up to date
    std::string now, big, small, button;        // the update: in the menu, and on its page
    float progress = -1;
    bool ready = false, busy = false, installs = false;     // busy: the page stays; installs: what the button does
    std::vector<ui::Menu::Line> speed;
    struct Network { std::string name, about; bool chosen, locked; };       // locked: its password is missing or wrong
    std::vector<Network> networks;              // the first is "Automatic"
    std::string wifi, wifiFoot;
  } facts;

  Page page() const { return page_; }
  bool isOpen() const { return page_ != Closed; }
  int list() const { return page_ == List ? list_ : -1; }   // the open drop-down list, -1 for none
  void openMenu(uint32_t ms) { go(Menu); used_ = ms; }
  void openStory(uint32_t ms) { go(Story); toEnd_ = true; used_ = ms; }      // starts at the newest
  void openDial(int h, int m) { go(Dial); down_ = false; hour_ = h; minute_ = m; }
  void openUpdates(uint32_t ms) { go(Updates); used_ = ms; }
  void close() { go(Closed); }

  Event touch(bool down, float x, float y, uint32_t ms, Settings &s);       // Changed: the choice is in `s`
  void glide(float dt, float height, const Settings &s);    // each frame; height of the history text
  bool wantsDial() { const bool w = wantsDial_; wantsDial_ = false; return w; }
  const std::string &network() const { return network_; }   // for Join and Setup; empty: automatic
  bool held() const { return down_; }
  void openNetworks(uint32_t ms) { go(Networks); used_ = ms; }
  int hour() const { return hour_; }
  int minute() const { return minute_; }
  uint32_t lastTouch() const { return used_; }
  void mark(int kind, int option, bool works);               // what a real request showed
  void reset() { for (auto &f : found_) f.clear(); for (auto &f : refused_) f.clear(); }
  void view(const Settings &s, const std::string &foot, ui::Menu &m) const;

 private:
  std::vector<int> rows(int kind, const Settings &s) const;  // options on show
  float most(const Settings &s) const;
  void go(Page p) { page_ = p; scroll_ = speed_ = 0; pressed_ = -1; sure_ = toEnd_ = false; if (p != List) list_ = -1; }
  void back() { go(page_ == Menu || page_ == Story ? Closed : page_ == Password ? Networks : Menu); }
  void turn(int button);
  enum { UPDATES = KINDS, SPEED, WIFI, ROWS };  // more rows than the lists
  int rowKind(int row) const {                  // an update that waits comes first, then the Wi-Fi
    if (row == ROWS - 1) return SPEED;
    if (facts.ready && !row) return UPDATES;
    if (facts.ready) row--;
    return !row ? (int)WIFI : row - 1;          // the row after the last list is UPDATES
  }
  std::string network_;
  int rowAt(float x, float y) const;
  Page page_ = Closed;
  bool down_ = false, dragging_ = false, sure_ = false, toEnd_ = false, wantsDial_ = false;
  int list_ = -1, pressed_ = -1, hour_ = 0, minute_ = 0;
  float x0_ = 0, y0_ = 0, x_ = 0, y_ = 0, from_ = 0, scroll_ = 0, speed_ = 0, height_ = 0;
  uint32_t used_ = 0, since_ = 0, again_ = 0, movedAt_ = 0;
  std::vector<int> found_[MODELS], refused_[MODELS];
};
