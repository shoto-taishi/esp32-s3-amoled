#include "live.h"

#include <cJSON.h>
#include <string.h>

#include "speech.h"

static bool starts(const std::string &s, const char *p) { return s.compare(0, strlen(p), p) == 0; }

bool Live::hears(const Settings &s) { return starts(s.live, "elevenlabs/") || starts(s.live, "google/") || starts(s.live, "x-ai/") || starts(s.live, "meta/"); }

int Live::open(const Settings &s, const History &past, bool connected, bool bare, const Cancel &c) {
  answered = false; dollars = 0; context = 0; item_.clear(); lastError_.clear();
  const int st = ws_.open("/api/alpha/realtime?model=" + s.live, s.key, connected, c);
  if (st != 101) return st;
  std::string about = instructions(s);
  if (past.size()) {
    about += "\n\nThe conversation so far:";
    for (auto &t : past.turns()) about += (t.first == "user" ? "\nUser: " : "\nYou: ") + t.second;
  }
  std::string b = "{\"type\":\"session.update\",\"session\":{\"type\":\"realtime\",\"instructions\":" + quoted(about);
  if (!bare) {
    const std::string voice = !s.liveVoice.empty() ? s.liveVoice : starts(s.live, "openai/") ? "marin" : s.live == "microsoft/realtime-flash-1" ? "en-US-AvaNeural" : "";
    // Only some companies write down what the caller said, and the others refuse the question.
    b += ",\"output_modalities\":[\"audio\"],\"audio\":{\"input\":{\"format\":{\"type\":\"audio/pcm\",\"rate\":24000},"
         "\"turn_detection\":{\"type\":\"server_vad\"";
    // The usual 500 ms only adds waiting, and the usual threshold of 0.5 takes more noise for a voice.
    if (starts(s.live, "openai/")) b += ",\"silence_duration_ms\":400,\"threshold\":0.6},\"noise_reduction\":{\"type\":\"far_field\"}";
    else b += "}";
    if (hears(s)) b += ",\"transcription\":{}";
    b += "},\"output\":{\"format\":{\"type\":\"audio/pcm\",\"rate\":24000}";
    if (!voice.empty()) b += ",\"voice\":" + quoted(voice);
    b += "}}";
    if (s.search) b += ",\"tools\":[{\"type\":\"openrouter:web_search\"}]";
  }
  b += "}}";
  if (ws_.send(b)) return 101;
  ws_.close();
  return 0;
}

int Live::check(const Settings &s, const std::string &model, bool connected, const Cancel &c) {
  const int st = ws_.open("/api/alpha/realtime?model=" + model, s.key, connected, c);
  ws_.close();
  return st;
}

bool Live::sound(const int16_t *pcm, size_t n) {
  std::string b = "{\"type\":\"input_audio_buffer.append\",\"audio\":\"";
  const size_t at = b.size();
  b.resize(at + (n * 2 + 2) / 3 * 4);
  base64((const uint8_t *)pcm, n * 2, &b[at]);
  b += "\"}";
  return ws_.send(b);
}

bool Live::stopAnswer(uint32_t ms, bool cancel) {
  bool ok = !cancel || ws_.send("{\"type\":\"response.cancel\"}");
  if (!item_.empty())                           // so that it remembers only what was heard
    ok = ok && ws_.send("{\"type\":\"conversation.item.truncate\",\"item_id\":" + quoted(item_) + ",\"content_index\":0,\"audio_end_ms\":" + std::to_string(ms) + "}");
  return ok;
}

// Sound makes up nearly all of the traffic, so take it out without a JSON tree.
static bool field(const std::string &m, const char *name, size_t &from, size_t &to) {
  const std::string k = std::string("\"") + name + "\"";
  size_t p = m.find(k);
  if (p == std::string::npos) return false;
  p += k.size();
  while (p < m.size() && (m[p] == ' ' || m[p] == ':')) p++;
  if (p >= m.size() || m[p] != '"') return false;
  from = p + 1;
  to = m.find('"', from);
  return to != std::string::npos;
}

int Live::poll(LiveEvent &e) {
  std::string m;
  e.kind = LiveEvent::Other;
  e.text.clear();
  const int r = ws_.poll(m);
  if (r <= 0) return r;
  size_t a, b;
  if (m.find("audio.delta\"") != std::string::npos && field(m, "delta", a, b)) {
    e.kind = LiveEvent::Sound;
    e.text = unbase64(m, a, b);
    if (field(m, "item_id", a, b)) item_ = m.substr(a, b - a);
    return 1;
  }
  cJSON *j = cJSON_Parse(m.c_str());
  if (!j) return 1;
  auto str = [](const cJSON *o, const char *n) { const cJSON *v = cJSON_GetObjectItem(o, n); return std::string(cJSON_IsString(v) ? v->valuestring : ""); };
  const std::string t = str(j, "type");
  if (t == "input_audio_buffer.speech_started") e.kind = LiveEvent::SpeechStart;
  else if (t == "input_audio_buffer.speech_stopped") e.kind = LiveEvent::SpeechEnd;
  else if (t == "conversation.item.input_audio_transcription.completed") { e.kind = LiveEvent::Heard; e.text = plain(str(j, "transcript")); }
  else if (t == "response.created") { e.kind = LiveEvent::Begin; item_.clear(); }
  else if (t == "response.output_audio_transcript.delta" || t == "response.audio_transcript.delta") { e.kind = LiveEvent::Words; e.text = str(j, "delta"); }
  else if (t == "response.done") {
    const cJSON *p = cJSON_GetObjectItem(j, "response");
    e.kind = LiveEvent::Done;
    e.text = str(p, "status");
    const cJSON *u = cJSON_GetObjectItem(p, "usage"), *in = cJSON_GetObjectItem(u, "input_tokens"), *out = cJSON_GetObjectItem(u, "output_tokens");
    if (cJSON_IsNumber(in) && in->valuedouble > 0) context = (int)(in->valuedouble + (cJSON_IsNumber(out) ? out->valuedouble : 0));
    if (e.text == "failed") {
      const cJSON *x = cJSON_GetObjectItem(cJSON_GetObjectItem(p, "status_details"), "error");
      lastError_ = str(x, "message");
      e.kind = LiveEvent::Failed;
      e.text = lastError_;
    } else if (e.text != "cancelled") answered = true;
  } else if (t == "openrouter.session.cost") {
    const cJSON *c = cJSON_GetObjectItem(j, "cost_dollars");
    if (cJSON_IsNumber(c)) dollars = (float)c->valuedouble;
  } else if (t == "error") {                    // most leave the conversation going; a fatal one is followed by a close
    const cJSON *x = cJSON_GetObjectItem(j, "error");
    const std::string code = str(x, "code");
    if (code != "session_option_ignored") lastError_ = str(x, "message");
    printf("live: %s, %s\n", code.c_str(), str(x, "message").c_str());
  }
  cJSON_Delete(j);
  return 1;
}

std::string Live::whyRefused(int st) const {
  if (st == 402) return "Live voice needs about $1 of OpenRouter credit.";       // it sets some aside for each session
  return st ? explain(st, ws_.refusal(), "Live voice") : "Live voice did not answer.";
}
std::string Live::whyClosed() const {
  return "Live voice stopped. " + (!lastError_.empty() ? lastError_ : ws_.closeReason()).substr(0, 90) +
         (ws_.closeCode() ? " (" + std::to_string(ws_.closeCode()) + ")" : "");
}
