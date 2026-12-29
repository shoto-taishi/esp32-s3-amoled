// One live voice conversation over OpenRouter's Realtime API. Plain C++.
#pragma once
#include "openrouter.h"
#include "ws.h"

struct LiveEvent {
  enum Kind { Other, SpeechStart, SpeechEnd, Heard, Begin, Sound, Words, Done, Failed } kind = Other;
  std::string text;                             // Heard, Words, Failed; for Sound the 16-bit samples at 24 kHz
};

class Live {
 public:
  explicit Live(Transport &t) : ws_(t) {}
  // 101 when open. `bare` leaves out every setting that a model might refuse.
  int open(const Settings &s, const History &past, bool connected, bool bare, const Cancel &c);
  int check(const Settings &s, const std::string &model, bool connected, const Cancel &c);      // opens and closes; returns as open()
  static bool hears(const Settings &s);         // does this model write down what the user says?
  bool sound(const int16_t *pcm, size_t n);     // mic, 24 kHz
  bool stopAnswer(uint32_t heardMs, bool cancel);            // the user cut the answer off after this long
  int poll(LiveEvent &e);                       // 1 an event, 0 nothing yet, -1 closed
  void close() { ws_.close(); }
  std::string whyRefused(int status) const;
  std::string whyClosed() const;
  bool answered = false;                        // at least one answer arrived
  float dollars = 0;                            // OpenRouter's running estimate, 0 if it sent none
  int context = 0;                              // tokens in the last answer and all that came before it, 0 if unknown

 private:
  Ws ws_;
  std::string item_, lastError_;
};
