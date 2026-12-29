// What the board measured about itself, for the Speed page. Plain C++; written by one task each.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string>

namespace perf {

// The last few values of something.
class Recent {
 public:
  void add(float v) { v_[n_++ % KEPT] = v; }
  int count() const { return n_ < KEPT ? n_ : KEPT; }
  float middle() const {                        // the median: one slow answer does not spoil it
    float s[KEPT];
    const int n = count();
    for (int i = 0; i < n; i++) { int j = i; const float v = v_[i]; while (j && s[j - 1] > v) { s[j] = s[j - 1]; j--; } s[j] = v; }
    return n ? s[n / 2] : 0;
  }
 private:
  static constexpr int KEPT = 9;
  float v_[KEPT] = {};
  int n_ = 0;
};

inline Recent liveReply, holdReply, hearing, thinking, speaking, joining;       // ms
inline volatile uint32_t connectMs = 0, liveMs = 0;
inline float fpsBusy = 0, fpsCalm = 0, drawMs = 0;

// From the end of a question to the first sound of the answer.
inline volatile uint32_t askedAt = 0;
inline volatile bool askedLive = false;
inline void asked(uint32_t at, bool live) { askedLive = live; askedAt = at | 1; }
inline void sounded(uint32_t at) {
  const uint32_t from = askedAt;
  if (!from) return;
  askedAt = 0;
  const uint32_t ms = at - from;
  if (ms < 30000) (askedLive ? liveReply : holdReply).add(ms);
}

// How fast the battery drains, awake and asleep, since the cable was last pulled out.
class Drain {
 public:
  void sample(bool onBattery, int percent, bool asleep, uint32_t ms) {
    if (!onBattery) { on_ = false; return; }
    if (!on_) { *this = Drain(); on_ = true; first_ = last_ = percent; at_ = ms; return; }
    const uint32_t dt = ms - at_;
    at_ = ms;
    ms_[asleep] += dt;
    if (percent < last_) { lost_[asleep] += last_ - percent; last_ = percent; }
  }
  bool any() const { return first_ >= 0; }
  int first() const { return first_; }
  int last() const { return last_; }
  uint32_t minutes(bool asleep) const { return ms_[asleep] / 60000; }
  float perHour(bool asleep) const { return lost_[asleep] < 2 ? -1 : lost_[asleep] * 3600000.0f / ms_[asleep]; }    // -1: too early to say
 private:
  bool on_ = false;
  int first_ = -1, last_ = 0, lost_[2] = {};
  uint32_t at_ = 0;
  uint64_t ms_[2] = {};
};
inline Drain drain;

inline std::string seconds(float ms) { char b[16]; snprintf(b, sizeof b, "%.2f s", ms / 1000); return b; }
inline std::string shown(const Recent &r) { return r.count() ? seconds(r.middle()) + " (" + std::to_string(r.count()) + ")" : "-"; }

}  // namespace perf
