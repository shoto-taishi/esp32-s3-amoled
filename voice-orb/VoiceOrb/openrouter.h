// The three OpenRouter calls that make up one turn. Plain C++.
#pragma once
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "http.h"

struct Settings {
  std::string ssid, pass, key;
  std::string chat = "google/gemini-3.5-flash-lite";
  std::string hear = "qwen/qwen3-asr-1.7b";     // Cantonese, Mandarin, English and 27 more
  std::string speak = "google/gemini-3.8-flash-lite-tts";
  std::string voice = "Kore";
  std::string prompt = DEFAULT_PROMPT;
  bool search = false;
  std::string zhSpeak = "google/gemini-3.8-flash-lite-tts", zhVoice = "Kore";   // for Chinese text
  std::string ap;                               // password of the board's own setup network
  std::string live = "openai/gpt-realtime-2.1-mini";   // hands-free; "off" uses the models above
  std::string liveVoice;                        // empty: the model's own
  std::string nets;                             // more Wi-Fi networks: see known.h
  std::string clock = "HKT-8";                  // time zone, or "hand" for a time set by hand
  std::string keep = "on";                      // the history: "on" or "off"
  std::string look = "orb";                     // "orb", "eye", "pet", "holo" or "ape"
  std::string wifi;                             // the network to try first; empty: the strongest
  static const char *const DEFAULT_PROMPT;
};

class History {
 public:
  void add(const char *role, const std::string &text);
  void dropLast() { if (!turns_.empty()) turns_.pop_back(); }
  void clear() { turns_.clear(); }
  size_t size() const { return turns_.size(); }
  const std::vector<std::pair<std::string, std::string>> &turns() const { return turns_; }
 private:
  std::vector<std::pair<std::string, std::string>> turns_;
};

// What a request cost. Listening and thinking say so in the reply. The voice, and an answer that was cut
// off, do not: then `later` names the request, for costOf().
struct Bill {
  double dollars = 0;
  int context = 0;                              // tokens that the model read and wrote, 0 if not a chat
  std::string later;
};
using Till = std::function<void(const Bill &)>;
// Asks what a request cost. Returns the HTTP status: 200 with `dollars` set, 404 when it is too early to say.
int costOf(Http &h, const Settings &s, const std::string &generation, const Cancel &c, double &dollars);

// Each returns true on success. On failure `error` holds a line to show, or is
// empty when the user cancelled.
bool transcribe(Http &h, const Settings &s, const int16_t *pcm, size_t samples,
                const Cancel &c, std::string &text, std::string &error, const Till &till = nullptr);
bool chat(Http &h, const Settings &s, const History &past, const Cancel &c,
          const std::function<void(const std::string &)> &onText, std::string &error, const Till &till = nullptr);
bool say(Http &h, const Settings &s, const std::string &text, const Cancel &c,
         const std::function<bool(const int16_t *, size_t)> &onAudio, std::string &error,   // 24 kHz mono
         bool cantonese = false,                // read Chinese text the Cantonese way
         const Till &till = nullptr);
// Tries a model with the smallest request there is. Returns the HTTP status, 0 without an answer.
int tryChat(Http &h, const Settings &s, const std::string &model, const Cancel &c);
int tryVoice(Http &h, const Settings &s, const std::string &model, const std::string &voice, bool chinese, const Cancel &c);

// Some models are closed to some keys or countries. On "Automatic", which is every setting at its
// default, the calls above step over to another model, and remember that for an hour or until this
// is called. A model that the user picked is never swapped: the error says that it is not available.
void forgetClosed();
bool checkKey(Http &h, const Settings &s, std::string &error);

std::string instructions(const Settings &s);     // the personality, and which language to answer in
std::string explain(int status, const std::string &json, const char *stage);   // an error in words
size_t base64(const uint8_t *in, size_t n, char *out);
std::string unbase64(const std::string &s, size_t from, size_t to);
std::string quoted(const std::string &s);       // JSON string with quotes
