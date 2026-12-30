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

// Notices when somebody starts and stops talking, also with a fan, a tap or a television on. Feed
// it 10 ms at a time, at 24 kHz. Loudness alone cannot tell a voice from noise, so it also looks for
// what only voices (and music) have: a pitch, which comes back several times a second.
class Vad {
 public:
  enum State { Waiting, Talking, Done };
  State run(const int16_t *pcm, size_t n);
  State state() const { return state_; }
  void restart() { state_ = Waiting; score_ = quiet_ = faint_ = voiced_ = 0; }   // keeps what it knows of the room
  float loud() const { return loud_; }          // level of the last block
  bool hot() const { return hot_; }             // it sounded like speech
 private:
  // Tuned on recorded speech (English, Cantonese, Mandarin) in household noise. In dB:
  static constexpr float OVER = 5, GIVE = 2;    // above the room to begin, and how much less will do to go on
  static constexpr float DROP = 8;              // what stays this far below the voice is not the voice
  static constexpr float PITCH = .5f, KEEP = .45f;      // how clear a pitch must be, to begin and to go on
  // In blocks of 10 ms:
  static constexpr int START = 14;              // two for each block with a voice, less one for each without
  static constexpr int HOLD = 25;               // a voice has a pitch at least this often
  static constexpr int STOP = 60, FAINT = 100;  // the end: this long without a voice, or with only a faint one
  static constexpr int LEAST = 13;              // with a pitch, or it was just a click or a cough
  static constexpr int ROOM = 10, PART = 25;    // the room's noise is the quietest of the last 2.5 s
  static constexpr int WINDOW = 160, LAST = 57; // 40 ms at 4 kHz; the longest pitch period, 70 Hz
  float pitch() const;
  State state_ = Waiting;
  float floor_ = -1, loud_ = 0, smooth_ = 0, voice_ = 0;
  float low_[ROOM], part_ = 0;
  int parts_ = 0, inPart_ = 0;
  float past_[WINDOW + LAST] = {};
  float rumble_ = 0, before_ = 0, soft_ = 0;    // filters
  bool hot_ = false;
  int score_ = 0, quiet_ = 0, faint_ = 0, voiced_ = 0, sinceVoice_ = 1000;
};

// The mic on its way to a live conversation. Between sentences it passes on silence instead of the
// room, or a fan would keep the other side listening for ever. The last 0.6 s wait here, and go out
// at once when somebody begins to talk, so that the first word is whole.
class Flow {
 public:
  void begin(int16_t *buf, uint32_t size) { buf_ = buf; size_ = size; }
  void clear() { in_ = out_ = open_ = due_ = 0; }
  void write(const int16_t *pcm, size_t n, bool talking);
  size_t read(int16_t *pcm, size_t n);          // copies up to n samples out
 private:
  static constexpr uint32_t BEFORE = 14400, MOST = 4800;        // samples at 24 kHz: 0.6 s, 0.2 s
  int16_t *buf_ = nullptr;
  uint32_t size_ = 0, in_ = 0, out_ = 0;
  uint32_t open_ = 0;                           // everything up to here may go out
  uint32_t due_ = 0;                            // silence to send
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
