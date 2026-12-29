// Audio maths and text cutting. Plain C++.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

// 24 kHz (what the codec runs at) down to 16 kHz (what speech recognition wants).
class Down24to16 {
 public:
  size_t run(const int16_t *in, size_t n, int16_t *out);   // returns samples written, at most n*2/3+1
 private:
  static constexpr int TAPS = 48;
  int16_t hist_[TAPS] = {};
  int at_ = 0, phase_ = 0;
};

// Any rate to 24 kHz, for voices that do not already use it.
class ToOut {
 public:
  void begin(int rate) { step_ = rate / 24000.0f; pos_ = 0; last_ = 0; same_ = rate == 24000; }
  template <class Sink> bool run(const int16_t *in, size_t n, Sink sink) {
    if (same_) return sink(in, n);
    int16_t out[256];
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
      while (pos_ < 1) {
        out[k++] = (int16_t)(last_ + (in[i] - last_) * pos_);
        pos_ += step_;
        if (k == 256) { if (!sink(out, k)) return false; k = 0; }
      }
      pos_ -= 1;
      last_ = in[i];
    }
    return !k || sink(out, k);
  }
 private:
  float step_ = 1, pos_ = 0;
  int last_ = 0;
  bool same_ = true;
};

// Notices when somebody starts and stops talking. Feed it 10 ms at a time.
class Vad {
 public:
  enum State { Waiting, Talking, Done };
  State run(const int16_t *pcm, size_t n);
  State state() const { return state_; }
  void restart() { state_ = Waiting; score_ = quiet_ = voiced_ = 0; }   // keeps what it knows of the room
  float loud() const { return loud_; }          // level of the last block
  bool hot() const { return hot_; }             // it was loud enough to be speech
 private:
  static constexpr int START = 8, STOP = 50, LEAST = 18;    // blocks: 80 ms, 500 ms, 180 ms
  State state_ = Waiting;
  float floor_ = -1, loud_ = 0;
  bool hot_ = false;
  int score_ = 0, quiet_ = 0, voiced_ = 0;
};

// Raises a quiet voice to a steady level, slowly, and only learns while somebody talks.
class Lift {
 public:
  void run(int16_t *pcm, size_t n, bool talking, float level);
 private:
  float gain_ = 2;
};

// Cuts silence from both ends and raises quiet recordings. Returns false if nobody spoke.
bool prepare(int16_t *pcm, size_t &start, size_t &count);
void wavHeader(uint8_t out[44], uint32_t dataBytes, uint32_t rate);

// Splits a streamed reply into pieces that are short enough to speak and to show.
class Chunker {
 public:
  void add(const std::string &text) { buf_ += text; }
  bool next(std::string &out, bool finished);   // finished: no more text will come
 private:
  std::string buf_;
  bool first_ = true;
};
bool hasHan(const std::string &s);               // Chinese characters or kana
bool isCantonese(const std::string &s);         // words that only written Cantonese uses
std::string plain(const std::string &s);        // drops markdown marks and extra spaces
