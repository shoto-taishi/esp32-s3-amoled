#include "openrouter.h"

#include <atomic>
#include <cJSON.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "speech.h"

const char *const Settings::DEFAULT_PROMPT =
    "You are a warm, quick-witted voice assistant living in a small pocket gadget. "
    "Your reply is read aloud, so answer in one to three short spoken sentences unless asked for more. "
    "Use plain words only: no lists, markdown, links or emoji. "
    "Reply in the language the person speaks. "
    "Their words come from speech recognition, so if something makes no sense, guess kindly or ask.";

// Always added, also to a personality the user wrote.
static const char *const LANGUAGES =
    "\n\nLanguage: answer in the language of the latest message. If it is Cantonese, which speech recognition may write in "
    "simplified characters and which shows in words such as 係, 唔, 嘅, 喺, 咗, 佢 or 啲, answer in everyday spoken Hong Kong "
    "Cantonese, written the way it is said in Traditional characters, never in Mandarin wording. If it is Mandarin, answer "
    "in Mandarin. Stay in Cantonese once the conversation is in Cantonese, unless the user switches.";

std::string instructions(const Settings &s) { return s.prompt + LANGUAGES; }

std::string quoted(const std::string &s) {
  std::string o = "\"";
  for (uint8_t c : s) {
    if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
    else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
    else o += (char)c;
  }
  return o + "\"";
}

void History::add(const char *role, const std::string &text) {
  turns_.push_back({role, text});
  size_t bytes = 0;
  for (auto &t : turns_) bytes += t.second.size();
  // Forget the oldest question and answer together, so that a question always comes first.
  while (turns_.size() > 2 && (turns_.size() > 20 || bytes > 8000 || turns_[0].first != "user")) {
    bytes -= turns_[0].second.size();
    turns_.erase(turns_.begin());
  }
}

static std::string messageIn(const std::string &json) {
  std::string m;
  if (cJSON *j = cJSON_Parse(json.c_str())) {
    const cJSON *e = cJSON_GetObjectItem(j, "error");
    const cJSON *t = cJSON_IsString(e) ? e : cJSON_GetObjectItem(e, "message");
    if (cJSON_IsString(t)) m = t->valuestring;
    cJSON_Delete(j);
  }
  return m;
}

std::string explain(int status, const std::string &json, const char *stage) {
  switch (status) {
    case 401: return "OpenRouter did not accept the key. Hold BOOT to change it.";
    case 402: return "Your OpenRouter credit is used up.";
    case 429: return "Too many requests. Try again in a moment.";
  }
  std::string m = messageIn(json);
  if (m.size() > 110) {
    size_t n = 107;
    while (n && ((uint8_t)m[n] & 0xC0) == 0x80) n--;
    m = m.substr(0, n) + "...";
  }
  return std::string(stage) + " failed" + (status == 200 ? "" : " (" + std::to_string(status) + ")") + (m.empty() ? "." : ": " + m);
}

static bool lost(Http &h, std::string &error) {
  error = h.cancelled() ? "" : "No answer from OpenRouter. Check the Wi-Fi.";
  return false;
}

// ---- What it costs --------------------------------------------------------------------
static double number(const cJSON *o, const char *name) {        // -1 if it is not there
  const cJSON *v = cJSON_GetObjectItem(o, name);
  return cJSON_IsNumber(v) && v->valuedouble >= 0 ? v->valuedouble : -1;
}

// After every request that was answered, also one that was cut off: it may still cost something.
static void charge(const Till &till, Http &h, double dollars, int context = 0, const std::string &id = "") {
  if (!till) return;
  Bill b;
  b.context = context;
  if (dollars >= 0) b.dollars = dollars;
  else b.later = !id.empty() ? id : h.generation();
  if (b.dollars > 0 || b.context || !b.later.empty()) till(b);
}

int costOf(Http &h, const Settings &s, const std::string &generation, const Cancel &c, double &dollars) {
  for (char x : generation) if (!isalnum((uint8_t)x) && x != '-' && x != '_') return 400;
  const int st = h.request("GET", "/api/v1/generation?id=" + generation, s.key, 0, nullptr, c, 10000);
  if (!st) return 0;
  const std::string r = h.readAll(16384);
  if (st != 200) return st;
  cJSON *j = cJSON_Parse(r.c_str());
  const double d = number(cJSON_GetObjectItem(j, "data"), "total_cost");
  cJSON_Delete(j);
  if (d < 0) return 404;
  dollars = d;
  return 200;
}

// ---- Speech to text -------------------------------------------------------------
size_t base64(const uint8_t *in, size_t n, char *out) {
  static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  char *o = out;
  for (size_t i = 0; i < n; i += 3) {
    const uint32_t v = in[i] << 16 | (i + 1 < n ? in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
    *o++ = T[v >> 18]; *o++ = T[v >> 12 & 63];
    *o++ = i + 1 < n ? T[v >> 6 & 63] : '=';
    *o++ = i + 2 < n ? T[v & 63] : '=';
  }
  return o - out;
}

std::string unbase64(const std::string &s, size_t from, size_t to) {
  std::string o;
  o.reserve((to - from) * 3 / 4);
  uint32_t v = 0;
  int bits = 0;
  for (; from < to; from++) {
    const char c = s[from];
    const int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
    if (d < 0) continue;
    v = v << 6 | d;
    if ((bits += 6) >= 8) { bits -= 8; o += (char)(v >> bits); }
  }
  return o;
}

static bool hearWith(Http &h, const Settings &s, const std::string &model, const int16_t *pcm, size_t samples,
                     const Cancel &c, std::string &text, std::string &error, int &st, double &cost) {
  const size_t bytes = samples * 2, total = 44 + bytes;
  std::string head = "{\"model\":" + quoted(model) + ",\"response_format\":\"json\",";
  // Several companies serve this open model. Ask for the fastest one first.
  if (model.find("whisper-large-v3") != std::string::npos) head += "\"provider\":{\"order\":[\"groq\"]},";
  head += "\"input_audio\":{\"format\":\"wav\",\"data\":\"";
  const std::string tail = "\"}}";
  const size_t length = head.size() + (total + 2) / 3 * 4 + tail.size();

  auto body = [&](Http &x) {
    if (!x.send(head.data(), head.size())) return false;
    uint8_t raw[1536];                          // a multiple of 3, so base64 joins up
    char enc[2048];
    wavHeader(raw, bytes, 16000);
    size_t have = 44, done = 0;
    const uint8_t *src = (const uint8_t *)pcm;
    while (have || done < bytes) {
      size_t k = sizeof raw - have;
      if (k > bytes - done) k = bytes - done;
      memcpy(raw + have, src + done, k);
      have += k; done += k;
      if (!x.send(enc, base64(raw, have, enc))) return false;
      have = 0;
    }
    return x.send(tail.data(), tail.size());
  };
  st = h.request("POST", "/api/v1/audio/transcriptions", s.key, length, body, c, 30000);
  if (!st) return lost(h, error);
  const std::string r = h.readAll(32768);
  if (h.cancelled()) return lost(h, error);
  if (st != 200) { error = explain(st, r, "Listening"); return false; }
  cJSON *j = cJSON_Parse(r.c_str());
  const cJSON *t = cJSON_GetObjectItem(j, "text");
  const bool ok = cJSON_IsString(t);
  cost = number(cJSON_GetObjectItem(j, "usage"), "cost");
  if (ok) {
    text = t->valuestring;
    const size_t tag = text.find("<asr_text>");  // Qwen's raw form: "language Cantonese<asr_text>..."
    if (tag != std::string::npos) text.erase(0, tag + 10);
    text = plain(text);
  }
  cJSON_Delete(j);
  if (!ok) error = "The speech model sent no text.";
  return ok;
}
// ---- Models that are closed here ---------------------------------------------------------
static std::atomic<uint32_t> journey{1};
void forgetClosed() { journey++; }

class Closed {                                  // one for each kind of request, as they run in different tasks
 public:
  bool has(const std::string &model, uint32_t ms) {
    for (auto &e : list_) if (e.model == model) return e.journey == journey && ms - e.at < 3600 * 1000;
    return false;
  }
  void note(int st, const std::string &model, uint32_t ms) {
    if (st != 403 && st != 404) return;         // region, privacy rule, or gone: it will not change soon
    printf("%s is closed here (%d)\n", model.c_str(), st);
    for (auto &e : list_) if (e.model == model) { e.at = ms; e.journey = journey; return; }
    if (list_.size() > 8) list_.erase(list_.begin());
    list_.push_back({model, ms, journey});
  }
 private:
  struct Entry { std::string model; uint32_t at, journey; };
  std::vector<Entry> list_;
};

// A model that the user picked is not swapped for another. This tells them what to do instead.
static std::string notHere(int st, const std::string &model, const std::string &error) {
  if (st != 403 && st != 404) return error;
  printf("%s: %s\n", model.c_str(), error.c_str());
  return model.substr(model.find('/') + 1) + " is not available here. Swipe left to choose another.";
}

// A wrong key, no credit, or the user moving on: another model would not help.
static bool final(int st, const std::string &error) { return st == 401 || st == 402 || error.empty(); }

bool transcribe(Http &h, const Settings &s, const int16_t *pcm, size_t samples,
                const Cancel &c, std::string &text, std::string &error, const Till &till) {
  static Closed closed;
  const std::string tries[] = {s.hear, "qwen/qwen3-asr-1.7b", "elevenlabs/scribe-v3", "openai/whisper-large-v3-turbo"};
  std::string first;
  for (int i = 0; i < 4; i++) {
    const std::string &m = tries[i];
    if ((i && m == s.hear) || (closed.has(m, h.now()) && i < 3)) continue;
    int st = 0;
    std::string e;
    double cost = -1;
    const bool ok = hearWith(h, s, m, pcm, samples, c, text, e, st, cost);
    if (st == 200) charge(till, h, cost);
    if (ok) { error.clear(); return true; }
    if (final(st, e)) { error = e; return false; }
    closed.note(st, m, h.now());
    if (first.empty()) first = e;               // what the chosen model said is the useful part
    if (!st) break;                             // no connection: another model would not help
  }
  error = first;
  return false;
}

// ---- Chat --------------------------------------------------------------------------
// For "Automatic": open models with many hosts, for when the first one is closed to this key or country.
static const char *const SPARE_CHATS[] = {"qwen/qwen3-next-80b-a3b-instruct", "deepseek/deepseek-v3.2"};

// These think before they speak unless told not to, which would take too long here.
static bool canSkipThinking(const std::string &m) {
  return m == "qwen/qwen4-35b-a3b" || m == "deepseek/deepseek-v4.1-flash-1214" || m == "anthropic/claude-haiku-5.5";
}

static bool chatWith(Http &h, const Settings &s, const std::vector<std::string> &models, const History &past, const Cancel &c,
                     const std::function<void(const std::string &)> &onText, std::string &error, int &st, const Till &till) {
  std::string b = "{\"models\":[";                // OpenRouter tries them in this order within one request
  for (size_t i = 0; i < models.size(); i++) b += (i ? "," : "") + quoted(models[i]);
  b += "],\"stream\":true,\"max_tokens\":2000,\"provider\":{\"sort\":\"latency\"},";
  if (canSkipThinking(models[0])) b += "\"reasoning\":{\"effort\":\"none\"},";
  if (s.search) b += "\"tools\":[{\"type\":\"openrouter:web_search\",\"parameters\":{\"max_results\":3}}],";
  b += "\"messages\":[{\"role\":\"system\",\"content\":" + quoted(instructions(s)) + "}";
  for (auto &t : past.turns()) b += ",{\"role\":\"" + t.first + "\",\"content\":" + quoted(t.second) + "}";
  b += "]}";
  st = h.request("POST", "/api/v1/chat/completions", s.key, b.size(),
                           [&](Http &x) { return x.send(b.data(), b.size()); }, c, 60000);
  if (!st) return lost(h, error);
  if (st != 200) {
    error = explain(st, h.readAll(8192), "The chat model");
    if (h.cancelled()) error.clear();
    return false;
  }

  // The last event says what it cost. An answer that is cut off never gets there.
  struct Tab {
    const Till &till; Http &h; double cost; int context; std::string id;
    ~Tab() { charge(till, h, cost, context, id); }
  } tab{till, h, -1, 0, ""};

  // Server-sent events: one JSON object per "data:" line.
  std::string l;
  char buf[512];
  bool any = false, finished = false;
  int n;
  while ((n = h.read(buf, sizeof buf)) > 0) {
    for (int i = 0; i < n; i++) {
      if (buf[i] != '\n') { if (l.size() < 65536) l += buf[i]; continue; }
      if (l.compare(0, 5, "data:") == 0) {
        const char *d = l.c_str() + 5;
        while (*d == ' ') d++;
        if (!strncmp(d, "[DONE]", 6)) finished = true;
        else if (cJSON *j = cJSON_Parse(d)) {
          if (cJSON_GetObjectItem(j, "error")) error = explain(200, d, "The chat model");
          const cJSON *id = cJSON_GetObjectItem(j, "id"), *usage = cJSON_GetObjectItem(j, "usage");
          if (tab.id.empty() && cJSON_IsString(id)) tab.id = std::string(id->valuestring).substr(0, 80);
          if (cJSON_IsObject(usage)) {
            tab.cost = number(usage, "cost");
            const double in = number(usage, "prompt_tokens"), out = number(usage, "completion_tokens");
            if (in >= 0) tab.context = (int)(in + (out > 0 ? out : 0));
          }
          const cJSON *choice = cJSON_GetArrayItem(cJSON_GetObjectItem(j, "choices"), 0);
          const cJSON *t = cJSON_GetObjectItem(cJSON_GetObjectItem(choice, "delta"), "content");
          if (cJSON_IsString(t) && *t->valuestring) { any = true; onText(t->valuestring); }
          cJSON_Delete(j);
        }
      }
      l.clear();
    }
  }
  if (h.cancelled()) return lost(h, error);
  if (!error.empty()) { h.close(); return false; }
  if (n < 0 && !finished) return lost(h, error);
  if (!any) { error = "The chat model sent an empty reply. Try another model."; return false; }
  return true;
}

bool chat(Http &h, const Settings &s, const History &past, const Cancel &c,
          const std::function<void(const std::string &)> &onText, std::string &error, const Till &till) {
  static Closed closed;
  if (s.chat != Settings().chat) {
    int st = 0;
    if (chatWith(h, s, {s.chat}, past, c, onText, error, st, till)) return true;
    error = notHere(st, s.chat, error);
    return false;
  }
  std::vector<std::string> models = {s.chat};
  for (auto m : SPARE_CHATS) if (s.chat != m) models.push_back(m);
  bool heard = false;
  auto sink = [&](const std::string &d) { heard = true; onText(d); };
  std::string first;
  if (closed.has(s.chat, h.now())) models.erase(models.begin());
  for (int st; !models.empty(); models.erase(models.begin())) {     // in case the whole list is turned away for one of them
    std::string e;
    if (chatWith(h, s, models, past, c, sink, e, st, till)) { error.clear(); return true; }
    if (heard || !st || final(st, e)) { error = e; return false; }
    if (models[0] == s.chat) closed.note(st, s.chat, h.now());
    if (first.empty()) first = e;
  }
  error = first;
  return false;
}

// ---- Text to speech ------------------------------------------------------------------
static bool sayWith(Http &h, const Settings &s, const std::string &model, const std::string &voice, bool cantonese,
                    const std::string &text, const Cancel &c,
                    const std::function<bool(const int16_t *, size_t)> &onAudio, std::string &error, int &st) {
  std::string b = "{\"model\":" + quoted(model) + ",\"input\":" + quoted(text) + ",\"response_format\":\"pcm\"";
  if (!voice.empty()) b += ",\"voice\":" + quoted(voice);
  if (cantonese && model.compare(0, 17, "google/gemini-3.8") == 0)
    b += ",\"instructions\":\"Native Hong Kong Cantonese speaker, natural and friendly. Read everything in Cantonese.\"";
  b += "}";
  st = h.request("POST", "/api/v1/audio/speech", s.key, b.size(),
                           [&](Http &x) { return x.send(b.data(), b.size()); }, c, 30000);
  if (!st) return lost(h, error);
  if (st != 200 || h.contentType().find("json") != std::string::npos) {
    error = explain(st, h.readAll(8192), "The voice");
    if (h.cancelled()) error.clear();
    return false;
  }
  if (h.contentType().find("mpeg") != std::string::npos) {
    h.close();
    error = "This voice model only sends MP3. Pick one that supports PCM.";
    return false;
  }
  // PCM carries no header. OpenRouter's voices use 24 kHz unless they say otherwise.
  int rate = model.compare(0, 7, "heygen/") == 0 ? 44100 : 24000;
  const size_t at = h.contentType().find("rate=");
  if (at != std::string::npos) {
    const int r = atoi(h.contentType().c_str() + at + 5);
    if (r >= 8000 && r <= 48000) rate = r;
  }
  alignas(2) uint8_t buf[2048];
  size_t have = 0, total = 0;
  int n = 1;
  // Some models send a WAV file all the same. Step over its header.
  auto dataAt = [&] {                           // where the samples start, 0 if not seen yet
    for (size_t at = 12; at + 8 <= have; at += 8 + (buf[at + 4] | buf[at + 5] << 8)) if (!memcmp(buf + at, "data", 4)) return at + 8;
    return (size_t)0;
  };
  while ((have < 44 || (!memcmp(buf, "RIFF", 4) && !dataAt() && have < 1024)) && (n = h.read(buf + have, sizeof buf - have)) > 0) have += n;
  if (have >= 44 && !memcmp(buf, "RIFF", 4)) {
    rate = buf[24] | buf[25] << 8 | buf[26] << 16;
    if (rate < 8000 || rate > 48000 || buf[22] != 1 || buf[34] != 16) { h.close(); error = "The voice model sent a sound format I can't play."; return false; }
    const size_t at = dataAt() ? dataAt() : 44;
    have -= at;
    memmove(buf, buf + at, have);
  }
  ToOut conv;
  conv.begin(rate);
  auto feed = [&] {
    const size_t k = have / 2;
    if (k && !conv.run((const int16_t *)buf, k, onAudio)) return false;
    total += k;
    if (have & 1) buf[0] = buf[have - 1];       // half a sample waits for its other half
    have &= 1;
    return true;
  };
  bool wanted = feed();                         // what is in the buffer already goes first
  while (wanted && n > 0 && (n = h.read(buf + have, sizeof buf - have)) > 0) { have += n; wanted = feed(); }
  if (!wanted) { h.close(); return lost(h, error); }
  if (n < 0) return lost(h, error);
  if (!total) { error = "The voice model sent no sound."; return false; }
  return true;
}

bool say(Http &h, const Settings &s, const std::string &text, const Cancel &c,
         const std::function<bool(const int16_t *, size_t)> &onAudio, std::string &error, bool cantonese, const Till &till) {
  static Closed closed;
  struct Voice { std::string model, voice; };
  std::vector<Voice> tries;
  const Settings def;
  const bool own = hasHan(text) && !s.zhSpeak.empty();
  if (own ? s.zhSpeak != def.zhSpeak || s.zhVoice != def.zhVoice : s.speak != def.speak || s.voice != def.voice) {
    const Voice v = own ? Voice{s.zhSpeak, s.zhVoice} : Voice{s.speak, s.voice};
    int st = 0;
    const bool ok = sayWith(h, s, v.model, v.voice, cantonese, text, c, onAudio, error, st);
    if (st == 200) charge(till, h, -1);
    if (ok) return true;
    error = notHere(st, v.model, error);
    return false;
  }
  if (hasHan(text)) {
    tries.push_back(s.zhSpeak.empty() ? Voice{s.speak, s.voice} : Voice{s.zhSpeak, s.zhVoice});
    tries.push_back({"elevenlabs/eleven-v4-turbo", "sarah"});       // lists Cantonese and Mandarin
    if (!cantonese) tries.push_back({"hexgrad/kokoro-82m", "zf_xiaobei"});    // knows Mandarin only
  } else {
    tries.push_back({s.speak, s.voice});
    tries.push_back({"hexgrad/kokoro-82m", "af_heart"});
    tries.push_back({"elevenlabs/eleven-v4-turbo", "sarah"});
  }
  bool heard = false;
  auto sink = [&](const int16_t *p, size_t n) { heard = true; return onAudio(p, n); };
  std::string first;
  for (size_t i = 0; i < tries.size(); i++) {
    const Voice &v = tries[i];
    if ((i && v.model == tries[0].model) || (closed.has(v.model, h.now()) && i + 1 < tries.size())) continue;
    int st = 0;
    std::string e;
    const bool ok = sayWith(h, s, v.model, v.voice, cantonese, text, c, sink, e, st);
    if (st == 200) charge(till, h, -1);
    if (ok) { error.clear(); return true; }
    if (heard || final(st, e)) { error = e; return false; }
    closed.note(st, v.model, h.now());
    if (first.empty()) first = e;
    if (!st) break;
  }
  error = first;
  return false;
}

int tryChat(Http &h, const Settings &s, const std::string &model, const Cancel &c) {
  const std::string b = "{\"model\":" + quoted(model) + ",\"max_tokens\":16," + (canSkipThinking(model) ? "\"reasoning\":{\"effort\":\"none\"}," : "") +
                        "\"messages\":[{\"role\":\"user\",\"content\":\"Say OK.\"}]}";
  const int st = h.request("POST", "/api/v1/chat/completions", s.key, b.size(), [&](Http &x) { return x.send(b.data(), b.size()); }, c, 12000);
  if (st) h.readAll(16384);
  return st;
}
int tryVoice(Http &h, const Settings &s, const std::string &model, const std::string &voice, bool chinese, const Cancel &c) {
  int st = 0;
  std::string e;
  return sayWith(h, s, model, voice, false, chinese ? "好。" : "OK.", c, [](const int16_t *, size_t) { return true; }, e, st) ? 200 : st == 200 ? 0 : st;
}

bool checkKey(Http &h, const Settings &s, std::string &error) {
  const int st = h.request("GET", "/api/v1/key", s.key, 0, nullptr, nullptr, 15000);
  if (!st) return lost(h, error);
  const std::string r = h.readAll(8192);
  if (st == 200) return true;
  error = explain(st, r, "The key check");
  return false;
}
