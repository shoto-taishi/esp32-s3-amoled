#include "audio.h"

#include <Arduino.h>
#include <deque>
#include <driver/i2s_std.h>
#include <freertos/semphr.h>

#include "board.h"
#include "perf.h"
#include "speech.h"

namespace audio {

static constexpr gpio_num_t MCLK = GPIO_NUM_16, BCLK = GPIO_NUM_9, WS = GPIO_NUM_45;
static constexpr gpio_num_t TO_CODEC = GPIO_NUM_8, FROM_CODEC = GPIO_NUM_10;
static constexpr int AMP = 46, RATE = 24000, BLOCK = 240;       // 10 ms
static constexpr uint32_t RING = RATE * 40;
static constexpr uint32_t HEAD_START = RATE * 8 / 100;                 // buffered before the voice starts
static constexpr uint32_t HEAD_AGAIN = RATE * 25 / 100;                // and after it ran dry, which shows a slow line
static constexpr uint32_t UNTIL_HEARD = 80;                            // ms: the amplifier starts, and the codec's queue comes first
static constexpr int BEEP = RATE * 15 / 100;

static i2s_chan_handle_t tx, rx;
static int16_t *takes[2], *ring;
static volatile int take = 0;
static volatile bool recording = false;
static volatile size_t count = 0;
static volatile float mic = 0, voice = 0, gain = 1;
static volatile int beep = 0;                                   // samples of the volume beep still to play

static SemaphoreHandle_t lock;
struct Guard { Guard() { xSemaphoreTake(lock, portMAX_DELAY); } ~Guard() { xSemaphoreGive(lock); } };
static SemaphoreHandle_t recLock;                               // also guards the next few
static Vad vad;
static bool waiting = false;                                    // recording until somebody has spoken
static int16_t *flow;                                           // the mic as a stream
static constexpr uint32_t FLOW = RATE * 12;
static uint32_t flowIn = 0, flowOut = 0;
static bool flowing = false;
static volatile uint32_t lastSound = 0;
static volatile bool ampOn = false;
static volatile uint32_t voiceAt = 0;

// All under `lock`.
static uint32_t turnNow = 0;
static volatile uint32_t written = 0, played = 0;
static bool ended = false, started = false;
static uint32_t gather = HEAD_START;
static std::deque<std::pair<uint32_t, std::string>> marks;
static std::string caption;

// ---- Codec: Espressif's ES8311 driver sequence, as used in Waveshare's demo, for 24 kHz ----
static bool startCodec() {
  bool ok = true;
  auto w = [&](uint8_t r, uint8_t v) { ok = board::codecWrite(r, v) && ok; };
  auto change = [&](uint8_t r, uint8_t keep, uint8_t set) {
    uint8_t v = 0;
    ok = board::codecRead(r, v) && ok;
    w(r, (v & keep) | set);
  };
  w(0x00, 0x1F); delay(20); w(0x00, 0x00); w(0x00, 0x80);
  w(0x0B, 0x00); w(0x0C, 0x00); w(0x10, 0x1F); w(0x11, 0x7F);   // analogue supplies, as in Espressif's driver
  w(0x01, 0x3F);                    // clocks on, master clock from its own pin
  change(0x02, 0x07, 0x00);         // 6.144 MHz master clock = 256 x 24 kHz
  w(0x03, 0x10); w(0x04, 0x10); w(0x05, 0x00);
  change(0x06, 0xC0, 0x03);
  change(0x07, 0xC0, 0x00);
  w(0x08, 0xFF);
  change(0x00, 0xBF, 0x00);         // follow the ESP32's clocks
  w(0x09, 0x0C); w(0x0A, 0x0C);     // I2S, 16 bit
  w(0x0D, 0x01); w(0x0E, 0x02); w(0x12, 0x00); w(0x13, 0x10);
  w(0x1C, 0x6A); w(0x37, 0x08);
  w(0x17, 0xC8); w(0x14, 0x1A);     // analogue mic
  w(0x16, 0x03);                    // mic gain, as in the demo
  w(0x31, 0x00);                    // not muted
  w(0x32, 0xBF);                    // 0 dB; volume is set in software
  w(0x45, 0x00);
  return ok;
}

static volatile bool resting = false, micRests = false, speakerRests = false;
static void restCodec() {           // Espressif's suspend sequence for the ES8311
  static const uint8_t S[][2] = {{0x32, 0x00}, {0x17, 0x00}, {0x0E, 0xFF}, {0x12, 0x02}, {0x14, 0x00}, {0x0D, 0xFA}, {0x15, 0x00},
                                 {0x02, 0x10}, {0x00, 0x00}, {0x00, 0x1F}, {0x01, 0x30}, {0x01, 0x00}, {0x45, 0x00}, {0x0D, 0xFC}, {0x02, 0x00}};
  for (auto &r : S) board::codecWrite(r[0], r[1]);
}

static bool startBus() {
  i2s_chan_config_t c = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  c.dma_desc_num = 6;
  c.dma_frame_num = BLOCK;
  c.auto_clear = true;              // silence when there is nothing to play
  if (i2s_new_channel(&c, &tx, &rx) != ESP_OK) return false;
  i2s_std_config_t s = {
      .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),
      .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
      .gpio_cfg = {.mclk = MCLK, .bclk = BCLK, .ws = WS, .dout = TO_CODEC, .din = FROM_CODEC, .invert_flags = {}},
  };
  s.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
  return i2s_channel_init_std_mode(tx, &s) == ESP_OK && i2s_channel_init_std_mode(rx, &s) == ESP_OK &&
         i2s_channel_enable(tx) == ESP_OK && i2s_channel_enable(rx) == ESP_OK;
}

static float loudness(const int16_t *p, int n, int stride, float full) {
  int64_t e = 0, m = 0;
  for (int i = 0; i < n; i++) { const int v = p[i * stride]; m += v; e += v * v; }
  m /= n;
  const float r = sqrtf(max(0.0f, (float)(e / n - m * m))) / full;
  return r > 1 ? 1 : sqrtf(r);
}

static void micTask(void *) {
  static int16_t in[BLOCK * 2], mono[BLOCK], low[BLOCK];
  Down24to16 down;
  Lift lift;
  for (;;) {
    if (resting) { micRests = true; mic = 0; vTaskDelay(pdMS_TO_TICKS(20)); continue; }
    micRests = false;
    size_t got = 0;
    if (i2s_channel_read(rx, in, sizeof in, &got, 1000) != ESP_OK || got < sizeof in) { vTaskDelay(1); continue; }
    for (int i = 0; i < BLOCK; i++) mono[i] = in[i * 2];         // the mic is on the left
    const size_t n = down.run(mono, BLOCK, low);
    mic = loudness(mono, BLOCK, 1, 2500);
    xSemaphoreTake(recLock, portMAX_DELAY);
    if (!sounding()) {                                           // never learn from our own voice
      vad.run(mono, BLOCK);
      if (vad.hot()) voiceAt = millis();
    }
    if (recording && count + n <= MAX_SAMPLES) {
      memcpy(takes[take] + count, low, n * 2);
      count = count + n;
      if (waiting && vad.state() == Vad::Waiting && count >= 16000) {     // keep the last 0.4 s, for the first sound of a word
        memmove(takes[take], takes[take] + count - 6400, 6400 * 2);
        count = 6400;
      }
    }
    if (flowing) {
      if (vad.state() == Vad::Done) vad.restart();
      lift.run(mono, BLOCK, vad.state() == Vad::Talking, vad.loud());
      for (int i = 0; i < BLOCK; i++) flow[flowIn++ % FLOW] = mono[i];
      if (flowIn - flowOut > FLOW) flowOut = flowIn - FLOW;
    }
    xSemaphoreGive(recLock);
  }
}

static void speakerTask(void *) {
  static int16_t mono[BLOCK], out[BLOCK * 2];
  uint32_t quietSince = millis();
  bool amp = false;
  for (;;) {
    ampOn = amp;
    if (resting && !amp) { speakerRests = true; vTaskDelay(pdMS_TO_TICKS(20)); continue; }
    speakerRests = false;
    uint32_t n = 0;
    {
      Guard g;
      const uint32_t have = written - played;
      if (!started && have && (ended || have >= gather)) { started = true; perf::sounded(millis() + UNTIL_HEARD); }
      if (started && have) {
        n = min<uint32_t>(have, BLOCK);
        while (!marks.empty() && marks.front().first <= played) { caption = marks.front().second; marks.pop_front(); }
        for (uint32_t i = 0; i < n; i++) mono[i] = ring[(played + i) % RING];
        played += n;
      } else if (started && !ended) { started = false; gather = HEAD_AGAIN; }      // ran dry: gather more this time
    }
    if (!n && beep > 0) {
      int left = beep;
      for (int i = 0; i < BLOCK; i++, left--)
        mono[i] = left > 0 ? (int16_t)(sinf(2 * PI * 880 / RATE * left) * 9000 * min(1.0f, min(left, BEEP - left) / 240.0f)) : 0;
      beep = left;
      n = BLOCK;
    }
    if (!n) {
      voice = 0;
      if (amp && millis() - quietSince > 400) { digitalWrite(AMP, LOW); amp = false; }
      vTaskDelay(pdMS_TO_TICKS(5));
      continue;
    }
    if (!amp) { digitalWrite(AMP, HIGH); amp = true; vTaskDelay(pdMS_TO_TICKS(20)); }
    quietSince = millis();
    lastSound = quietSince;
    voice = loudness(mono, n, 1, 9000);
    for (int i = 0; i < BLOCK; i++) {
      float v = i < (int)n ? mono[i] * gain : 0;
      const float a = fabsf(v);
      if (a > 20000) { const float z = a - 20000; v = copysignf(20000 + z / (1 + z / 12000), v); }   // soft limit
      out[i * 2] = out[i * 2 + 1] = (int16_t)v;
    }
    size_t sent;
    i2s_channel_write(tx, out, sizeof out, &sent, 1000);
  }
}

bool begin() {
  pinMode(AMP, OUTPUT);
  digitalWrite(AMP, LOW);
  lock = xSemaphoreCreateMutex();
  recLock = xSemaphoreCreateMutex();
  for (auto &t : takes) t = (int16_t *)ps_malloc(MAX_SAMPLES * 2);
  ring = (int16_t *)ps_malloc(RING * 2);
  flow = (int16_t *)ps_malloc(FLOW * 2);
  if (!takes[0] || !takes[1] || !ring || !flow) return false;
  if (!startBus()) return false;    // the codec needs the master clock before it is set up
  delay(10);
  return startCodec();
}

// ---- Chime and speaker test ---------------------------------------------------------------
// Plays one tone and returns how strong it is in the mic, ignoring the first 120 ms, which
// cover the audio still queued for the codec.
static int tone(float hz, int ms, float level) {
  static int16_t out[BLOCK * 2], in[BLOCK * 2];
  const int total = RATE / 1000 * ms, skip = RATE * 12 / 100;
  float re = 0, im = 0;
  int used = 0;
  for (int at = 0; at < total; at += BLOCK) {
    for (int i = 0; i < BLOCK; i++) {
      const int t = at + i;
      const float edge = min(1.0f, min(t, total - t) / 240.0f);     // no clicks
      out[i * 2] = out[i * 2 + 1] = (int16_t)(sinf(2 * PI * fmodf(hz * t / RATE, 1)) * level * edge);
    }
    size_t n = 0;
    i2s_channel_write(tx, out, sizeof out, &n, 200);
    if (i2s_channel_read(rx, in, sizeof in, &n, 200) != ESP_OK || n < sizeof in || at < skip) continue;
    for (int i = 0; i < BLOCK; i++) {
      const float a = 2 * PI * fmodf(hz * (at + i) / RATE, 1);
      re += in[i * 2] * cosf(a); im += in[i * 2] * sinf(a);
    }
    used += BLOCK;
  }
  return used ? (int)(2 * sqrtf(re * re + im * im) / used) : 0;
}

Heard chime(bool listen) {
  Heard h = {false, 0, 0};
  const float level = listen ? 16000 : min(16000.0f, 9000 * gain);
  if (listen) {
    tone(1000, 300, 0);                         // let the mic settle
    h.without = tone(1000, 300, level);         // what leaks through with the amplifier off
    tone(1000, 100, 0);
  }
  digitalWrite(AMP, HIGH);
  tone(1000, 50, 0);
  if (listen) h.with = tone(1000, 400, level);
  tone(1319, 130, level);
  tone(1760, 200, level);
  tone(1000, 80, 0);                            // let the queue run out
  digitalWrite(AMP, LOW);
  h.ok = h.with > 300 && h.with > 4 * h.without;
  return h;
}

void start() {
  xTaskCreatePinnedToCore(micTask, "mic", 4096, nullptr, 10, nullptr, 1);
  xTaskCreatePinnedToCore(speakerTask, "speaker", 4096, nullptr, 11, nullptr, 1);
}

void rest(bool on) {
  if (on == resting) return;
  if (on) {
    resting = true;
    for (int i = 0; i < 150 && !(micRests && speakerRests); i++) delay(10);
    if (!micRests || !speakerRests) { resting = false; return; }        // something sounds after all
    digitalWrite(AMP, LOW);
    i2s_channel_disable(tx);
    i2s_channel_disable(rx);
    restCodec();
    return;
  }
  i2s_channel_enable(tx);
  i2s_channel_enable(rx);
  delay(5);
  if (!startCodec() && !startCodec()) Serial.println("sound: the codec did not wake up");
  resting = false;
}

float micLevel() { return mic; }

// The codec still holds a few blocks when the last one is written, and the room rings on.
bool sounding() { return written != played || (ampOn && millis() - lastSound < 300); }

void stream(bool on) {
  xSemaphoreTake(recLock, portMAX_DELAY);
  if (on && !flowing) { flowIn = flowOut = 0; vad.restart(); }
  flowing = on;
  xSemaphoreGive(recLock);
}
size_t streamed(int16_t *pcm, size_t n) {
  xSemaphoreTake(recLock, portMAX_DELAY);
  if (n > flowIn - flowOut) n = flowIn - flowOut;
  for (size_t i = 0; i < n; i++) pcm[i] = flow[flowOut++ % FLOW];
  xSemaphoreGive(recLock);
  return n;
}
uint32_t lastVoice() { return voiceAt; }
Ear ear() {
  const Vad::State s = vad.state();
  return s == Vad::Done ? Ear::Done : s == Vad::Talking ? Ear::Talking : Ear::Waiting;
}

void startRecording(bool wait) {
  xSemaphoreTake(recLock, portMAX_DELAY);
  take = 1 - take;
  waiting = wait;
  vad.restart();
  count = 0;
  recording = true;
  xSemaphoreGive(recLock);
}
const int16_t *stopRecording(size_t &samples) {
  xSemaphoreTake(recLock, portMAX_DELAY);
  recording = false;
  samples = count;
  const int16_t *p = takes[take];
  xSemaphoreGive(recLock);
  return p;
}
size_t recorded() { return count; }

void newTurn(uint32_t turn) {
  Guard g;
  turnNow = turn;
  written = 0; played = 0;
  ended = started = false;
  gather = HEAD_START;
  marks.clear();
  caption.clear();
}

bool play(uint32_t turn, const int16_t *pcm, size_t n, const Cancel &c) {
  while (n) {
    if (c()) return false;
    uint32_t k;
    {
      Guard g;
      if (turn != turnNow) return false;
      k = min<uint32_t>(min<uint32_t>(n, RING - (written - played)), 512);
      for (uint32_t i = 0; i < k; i++) ring[(written + i) % RING] = pcm[i];
      written += k;
    }
    pcm += k; n -= k;
    if (!k) vTaskDelay(pdMS_TO_TICKS(20));
  }
  return true;
}

void mark(uint32_t turn, const std::string &text) {
  Guard g;
  if (turn == turnNow) marks.push_back({written, text});
}

void script(uint32_t turn, const Captions &c) {
  Guard g;
  if (turn != turnNow) return;
  marks.clear();
  for (auto &m : c) if (m.first >= played || &m == &c.back() || (&m)[1].first > played) marks.push_back(m);
}
uint32_t playedMs() { Guard g; return played / (RATE / 1000); }

void finish(uint32_t turn) {
  Guard g;
  if (turn == turnNow) ended = true;
}

State state(std::string &text, float &level) {
  Guard g;
  text = caption;
  level = voice;
  if (ended && written == played) return State::Finished;
  return caption.empty() ? State::Quiet : State::Playing;
}

void setVolume(int v) { gain = v * v / 10000.0f * 5; }      // 65 lifts quiet voices to about full scale
void tick() { beep = BEEP; }

}  // namespace audio
