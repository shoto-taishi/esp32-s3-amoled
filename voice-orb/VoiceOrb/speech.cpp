#include "speech.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

size_t Down24to16::run(const int16_t *in, size_t n, int16_t *out) {
  // Low-pass at 7.3 kHz seen from the 48 kHz grid, in two phases.
  static float h[2][TAPS];
  static bool ready = false;
  if (!ready) {
    const int N = TAPS * 2;
    float sum = 0, full[N];
    for (int i = 0; i < N; i++) {
      const float x = i - (N - 1) / 2.0f, f = 7300.0f / 48000.0f;
      const float s = sinf(2 * (float)M_PI * f * x) / ((float)M_PI * x);
      full[i] = s * (0.54f - 0.46f * cosf(2 * (float)M_PI * i / (N - 1)));
      sum += full[i];
    }
    for (int i = 0; i < N; i++) h[i & 1][i >> 1] = full[i] * 2 / sum;
    ready = true;
  }
  size_t w = 0;
  for (size_t i = 0; i < n; i++) {
    hist_[at_] = in[i];
    at_ = (at_ + 1) % TAPS;
    // Input sample i sits at 2i on the 48 kHz grid; outputs are every 3rd grid point.
    for (int p = 0; p < 2; p++) {
      if (phase_ == 0) {
        float a = 0;
        int k = at_;
        for (int t = 0; t < TAPS; t++) { k = k ? k - 1 : TAPS - 1; a += h[p][t] * hist_[k]; }
        out[w++] = (int16_t)(a > 32767 ? 32767 : a < -32768 ? -32768 : a);
      }
      phase_ = (phase_ + 1) % 3;
    }
  }
  return w;
}

bool prepare(int16_t *pcm, size_t &start, size_t &count) {
  constexpr size_t F = 320;                     // 20 ms at 16 kHz
  const size_t frames = count / F;
  if (frames < 12) return false;                // under a quarter second
  int16_t *p = pcm + start;
  // Remove the offset, then measure each frame.
  int64_t mean = 0;
  for (size_t i = 0; i < count; i++) mean += p[i];
  const int off = (int)(mean / (int64_t)count);
  std::vector<uint16_t> level(frames);
  for (size_t f = 0; f < frames; f++) {
    uint64_t e = 0;
    for (size_t i = f * F; i < (f + 1) * F; i++) { const int v = p[i] - off; e += (int64_t)v * v; }
    level[f] = (uint16_t)sqrtf((float)(e / F));
  }
  std::vector<uint16_t> sorted = level;
  std::vector<uint16_t> &s = sorted;
  for (size_t i = 1; i < s.size(); i++) {       // small and nearly sorted often enough
    const uint16_t v = s[i]; size_t j = i;
    while (j && s[j - 1] > v) { s[j] = s[j - 1]; j--; }
    s[j] = v;
  }
  const float noise = s[frames / 10], loud = s[frames - 1 - frames / 20];
  if (loud < 60) return false;
  float gate = noise * 2.5f;
  if (gate > loud * .25f) gate = loud * .25f;   // someone who speaks without a pause
  if (gate < 40) gate = 40;
  size_t a = 0, b = frames, voiced = 0;
  for (size_t f = 0; f < frames; f++) voiced += level[f] > gate;
  if (voiced < 6) return false;
  while (a < b && level[a] <= gate) a++;
  while (b > a && level[b - 1] <= gate) b--;
  a = a > 10 ? a - 10 : 0;                      // keep 200 ms around the speech
  b = b + 10 < frames ? b + 10 : frames;
  start += a * F;
  count = (b - a) * F;
  p = pcm + start;
  float gain = 5000.0f / loud;
  gain = gain < 1 ? 1 : gain > 12 ? 12 : gain;
  for (size_t i = 0; i < count; i++) {
    const float v = (p[i] - off) * gain;
    p[i] = (int16_t)(v > 32000 ? 32000 : v < -32000 ? -32000 : v);
  }
  return true;
}

void wavHeader(uint8_t o[44], uint32_t bytes, uint32_t rate) {
  auto u32 = [&](int i, uint32_t v) { for (int k = 0; k < 4; k++) o[i + k] = v >> (8 * k); };
  auto u16 = [&](int i, uint16_t v) { o[i] = v; o[i + 1] = v >> 8; };
  memcpy(o, "RIFF", 4); u32(4, 36 + bytes); memcpy(o + 8, "WAVEfmt ", 8);
  u32(16, 16); u16(20, 1); u16(22, 1); u32(24, rate); u32(28, rate * 2); u16(32, 2); u16(34, 16);
  memcpy(o + 36, "data", 4); u32(40, bytes);
}

static bool hanAt(const std::string &s, size_t i) {
  const uint8_t c = s[i];
  if (c >= 0xF0) return (c == 0xF0) && i + 1 < s.size() && (uint8_t)s[i + 1] >= 0xA0;   // U+20000 and up
  return c >= 0xE3 && c <= 0xE9;                // U+3000 to U+9FFF
}
bool hasHan(const std::string &s) {
  for (size_t i = 0; i < s.size(); i++) if (((uint8_t)s[i] & 0xC0) != 0x80 && hanAt(s, i)) {
    if (s.compare(i, 2, "\xE3\x80")) return true;                                       // not just punctuation
  }
  return false;
}
bool isCantonese(const std::string &s) {
  static const char *const WORDS[] = {"嘅", "唔", "冇", "喺", "咗", "哋", "嗰", "啲", "嚟", "佢", "睇", "乜", "嘢", "咁", "啱", "嘥", "嗌", "瞓", "諗", "谂",
                                      "揾", "搵", "攞", "噉", "係咪", "系咪", "係呀", "㗎", "喎", "囉", "點解", "点解", "邊度", "边度", "邊個", "边个", "幾時", "廣東話", "广东话"};
  for (auto w : WORDS) if (s.find(w) != std::string::npos) return true;
  for (size_t i = 0; (i = s.find("係", i)) != std::string::npos; i += 3) {     // "is", but 關係 and 聯係 are Mandarin too
    const std::string b = i >= 3 ? s.substr(i - 3, 3) : "";
    if (b != "關" && b != "聯" && b != "関") return true;
  }
  return false;
}

std::string plain(const std::string &s) {
  std::string o;
  for (size_t i = 0; i < s.size(); i++) {
    char c = s[i];
    if (c == '*' || c == '`' || c == '#') continue;
    if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    if (c == ' ' && (o.empty() || o.back() == ' ')) continue;
    o += c;
  }
  while (!o.empty() && o.back() == ' ') o.pop_back();
  if (o.size() > 2 && o[0] == '-' && o[1] == ' ') o.erase(0, 2);
  return o;
}

bool Chunker::next(std::string &out, bool finished) {
  constexpr size_t MAX = 150;                   // room: 1 for a letter, 3 for a Chinese character
  auto closes = [](const std::string &g) { return g == "」" || g == "』" || g == "”" || g == "）" || g == "》" || g == "】"; };
  // "Dr. Smith" and "J. Doe" are not sentence ends.
  auto title = [this](size_t dot) {
    size_t a = dot;
    while (a && isalpha((uint8_t)buf_[a - 1])) a--;
    return dot > a && dot - a <= 2 && isupper((uint8_t)buf_[a]) && dot + 1 < buf_.size() && buf_[dot + 1] == ' ';
  };
  for (;;) {
    const size_t MIN = first_ ? 12 : 30;        // start talking early, then prefer longer pieces
    size_t cut = 0, soft = 0, space = 0, chars = 0, room = 0, i = 0;
    for (; i < buf_.size() && !cut; chars++) {
      const uint8_t c = buf_[i];
      const int n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
      if (i + n > buf_.size()) break;           // half a character: the rest is on its way
      const size_t end = i + n;
      const bool han = hanAt(buf_, i) || c == 0xEF;
      if (room + (han ? 3 : 1) > MAX) { cut = soft ? soft : space ? space : i; break; }
      const std::string g = buf_.substr(i, n);
      const bool wide = g == "。" || g == "！" || g == "？";
      if (c == '\n' && chars) cut = end;
      else if (wide) {
        if (chars + 1 >= 6) {                   // take a closing quote along
          if (end + 3 > buf_.size() && !finished) return false;
          cut = end + 3 <= buf_.size() && closes(buf_.substr(end, 3)) ? end + 3 : end;
        }
      }
      else if (c == '.' && title(i)) {}
      else if ((c == '.' || c == '!' || c == '?') && chars + 1 >= MIN) {
        if (end < buf_.size() && (buf_[end] == ' ' || buf_[end] == '\n' || (c != '.' && (uint8_t)buf_[end] >= 0x80))) cut = end;
      }
      if (c == ' ') space = end;
      if ((c == ',' || c == ';' || c == ':') && room > (first_ ? 24 : MAX / 3) && end < buf_.size() && buf_[end] == ' ') soft = end;
      if (g == "，" || g == "；" || g == "：" || (g == "、" && !soft)) soft = end;
      if (first_ && soft == end && room >= 24) cut = end;     // the first words count most
      room += han ? 3 : 1;
      i = end;
    }
    if (!cut) {
      if (!finished || buf_.empty()) return false;
      cut = buf_.size();
    }
    out = plain(buf_.substr(0, cut));
    buf_.erase(0, cut);
    bool speakable = false;
    for (uint8_t c : out) speakable |= isalnum(c) || c >= 0x80;
    if (speakable) { first_ = false; return true; }
  }
}

// How much the last 40 ms repeat themselves, 0 to 1, at the periods of a voice (70 to 400 Hz).
float Vad::pitch() const {
  constexpr int FIRST = 10;
  const float *now = past_ + LAST;
  float e0 = 1, best = 0, r[LAST + 1];
  for (int i = 0; i < WINDOW; i++) e0 += now[i] * now[i];
  float e = 1;
  for (int i = 0; i < WINDOW; i++) e += now[i - FIRST + 1] * now[i - FIRST + 1];
  for (int lag = FIRST - 1; lag <= LAST; lag++) {
    if (lag >= FIRST) e += now[-lag] * now[-lag] - now[WINDOW - lag] * now[WINDOW - lag];
    float x = 0;
    for (int i = 0; i < WINDOW; i++) x += now[i] * now[i - lag];
    r[lag] = x / sqrtf(e0 * (e > 1 ? e : 1));
  }
  // Only a peak counts: rumble is alike at every short period.
  for (int lag = FIRST; lag < LAST; lag++)
    if (r[lag] > best && r[lag] >= r[lag - 1] && r[lag] >= r[lag + 1]) best = r[lag];
  return best;
}

Vad::State Vad::run(const int16_t *p, size_t n) {
  // Down to 4 kHz without the rumble below a voice. That is where a pitch shows best.
  const size_t k = n / 6;
  memmove(past_, past_ + k, (WINDOW + LAST - k) * sizeof(float));
  float e = 0;
  for (size_t i = 0, w = WINDOW + LAST - k; w < WINDOW + LAST; w++) {
    float s = 0;
    for (int j = 0; j < 6; j++, i++) {
      if (floor_ < 0 && !i) before_ = p[0];     // the codec's offset
      rumble_ = .974f * (rumble_ + p[i] - before_);     // 100 Hz
      before_ = p[i];
      soft_ += .4f * (rumble_ - soft_);
      s += soft_;
      e += rumble_ * rumble_;
    }
    past_[w] = s / 6;
  }
  loud_ = sqrtf(e / n > 1 ? e / n : 1);
  const float db = 20 * log10f(loud_);
  if (floor_ < 0) { floor_ = smooth_ = part_ = db < 45 ? db : 45; for (auto &l : low_) l = floor_; }      // may start in the middle of a word
  // The room's noise is the quietest moment of the last seconds: even fast speech has gaps.
  smooth_ += (db - smooth_) * .25f;
  if (smooth_ < part_) part_ = smooth_;
  if (++inPart_ >= PART) { low_[parts_++ % ROOM] = part_; part_ = smooth_; inPart_ = 0; }
  float low = part_;
  for (auto l : low_) if (l < low) low = l;
  floor_ = low;
  const float gate = floor_ + OVER > 34 ? floor_ + OVER : 34;             // 34 dB is a level of 50
  const float tone = db > gate - 3 ? pitch() : 0;
  const bool voice = db > gate && tone > PITCH;
  sinceVoice_ = tone > KEEP ? 0 : sinceVoice_ + 1;
  // What stays much quieter than the voice that began is something else: see faint_.
  if (voice) voice_ += (smooth_ - voice_) * (smooth_ > voice_ ? .2f : .01f);
  hot_ = db > gate - GIVE && sinceVoice_ < HOLD;
  if (state_ == Waiting) {
    score_ += voice ? 2 : -1;
    if (score_ < 0) score_ = 0;
    if (score_ >= START) { state_ = Talking; voice_ = smooth_; quiet_ = faint_ = 0; voiced_ = START / 2; }
  } else if (state_ == Talking) {
    voiced_ += tone > PITCH;
    quiet_ = hot_ ? 0 : quiet_ + 1;
    faint_ = hot_ && smooth_ > voice_ - DROP ? 0 : faint_ + 1;
    if (quiet_ >= STOP || faint_ >= FAINT) {
      state_ = voiced_ >= LEAST ? Done : Waiting;             // a click or a cough is not a question
      score_ = 0;
    }
  }
  return state_;
}

void Flow::write(const int16_t *p, size_t n, bool talking) {
  for (size_t i = 0; i < n; i++) buf_[in_++ % size_] = p[i];
  if (in_ - out_ > size_) out_ = in_ - size_;
  if (talking) { open_ = in_; due_ = 0; return; }
  due_ = due_ + n < MOST ? due_ + n : MOST;
  if (out_ >= open_ && in_ - out_ > BEFORE) out_ = in_ - BEFORE;
}
size_t Flow::read(int16_t *p, size_t n) {
  if (open_ > out_) {
    if (n > open_ - out_) n = open_ - out_;
    for (size_t i = 0; i < n; i++) p[i] = buf_[out_++ % size_];
    return n;
  }
  if (n > due_) n = due_;
  due_ -= n;
  memset(p, 0, n * 2);
  return n;
}

void Lift::run(int16_t *p, size_t n, bool talking, float level) {
  if (talking && level > 40) {
    float want = 3500 / level;
    want = want < 1 ? 1 : want > 8 ? 8 : want;
    gain_ += (want - gain_) * (want < gain_ ? .05f : .01f);
  }
  for (size_t i = 0; i < n; i++) {
    const float v = p[i] * gain_;
    p[i] = (int16_t)(v > 32000 ? 32000 : v < -32000 ? -32000 : v);
  }
}
