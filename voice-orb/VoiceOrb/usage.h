// What the conversation has cost so far, and how much of it the model reads. Plain C++.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string>
#include <vector>

// It starts from zero with each new conversation. What arrives late for an older one is dropped.
class Usage {
 public:
  struct Owed { uint32_t talk; std::string id; uint32_t due; int tries; };      // a request whose price is not known yet

  uint32_t talk() const { return talk_; }
  void startOver() { talk_++; dollars_ = 0; context_ = 0; missing_ = false; owed_.clear(); }

  void add(uint32_t talk, double dollars, int context) {
    if (talk != talk_) return;
    dollars_ += dollars;
    if (context) context_ = context;
  }
  void owe(uint32_t talk, const std::string &id, uint32_t ms) {
    if (talk != talk_) return;
    if (owed_.size() >= MOST) { owed_.erase(owed_.begin()); missing_ = true; }
    owed_.push_back({talk, id, ms + FIRST, 0});
  }
  // OpenRouter needs a moment before it can tell a price. False if none is due yet.
  bool due(uint32_t ms, Owed &o) const {
    for (auto &x : owed_) if ((int32_t)(ms - x.due) >= 0) { o = x; return true; }
    return false;
  }
  bool waiting() const { return !owed_.empty(); }
  void paid(const Owed &o, double dollars) {
    for (size_t i = 0; i < owed_.size(); i++) if (owed_[i].id == o.id) { owed_.erase(owed_.begin() + i); add(o.talk, dollars, 0); return; }
  }
  void later(const Owed &o, uint32_t ms) {      // not known yet, or no answer
    for (size_t i = 0; i < owed_.size(); i++) if (owed_[i].id == o.id) {
      if (++owed_[i].tries >= TRIES) { owed_.erase(owed_.begin() + i); missing_ = true; }
      else owed_[i].due = ms + (FIRST << owed_[i].tries);
      return;
    }
  }

  std::string cost() const {                    // "+" when a part of it could not be found out
    char b[24];
    if (dollars_ > 0 && dollars_ < .0005) return "<$0.001";
    snprintf(b, sizeof b, dollars_ < .0995 ? "$%.3f" : dollars_ < 99.5 ? "$%.2f" : "$%.0f", dollars_);
    return b + std::string(missing_ ? "+" : "");
  }
  std::string context() const {
    char b[24];
    if (context_ < 1000) snprintf(b, sizeof b, "%d ctx", context_);
    else if (context_ < 9950) snprintf(b, sizeof b, "%.1fK ctx", context_ / 1000.0);
    else if (context_ < 999500) snprintf(b, sizeof b, "%.0fK ctx", context_ / 1000.0);
    else snprintf(b, sizeof b, "%.1fM ctx", context_ / 1e6);
    return b;
  }

 private:
  static constexpr size_t MOST = 40;
  static constexpr int TRIES = 6;
  static constexpr uint32_t FIRST = 1500;       // then 3, 6, 12, 24 and 48 seconds
  uint32_t talk_ = 1;
  double dollars_ = 0;
  int context_ = 0;
  bool missing_ = false;
  std::vector<Owed> owed_;
};
