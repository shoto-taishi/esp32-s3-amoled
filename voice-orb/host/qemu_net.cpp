// Emulator build only: requests travel over two serial ports to host/mock.js, the
// mic hears a tone, the speaker counts samples, and a script plays the finger.
#include <Arduino.h>
#include <driver/i2s_std.h>
#include <driver/uart.h>
#include "../VoiceOrb/net.h"
#include "../VoiceOrb/openrouter.h"
#include "../VoiceOrb/portal.h"
#include "../VoiceOrb/board.h"
void useExternalMemoryForTls() {}
static int ports = 0;
static int portOf(OpenRouterLink *l) { if (l->host() != "openrouter.ai") return 1; static OpenRouterLink *o[2]; for (int i = 0; i < ports; i++) if (o[i] == l) return i + 1; o[ports++] = l; return ports; }
// See proxy.js. Put together at run time, because a firmware file that travels as an update must not contain them.
static const char *mark(const char *word) { static char b[2][13]; char *m = b[*word == 'G']; for (int i = 0; i < 6; i++) m[i + 3] = word[i]; m[0] = m[11] = 1; m[1] = m[10] = (char)0xFE; m[2] = m[9] = '#'; return m; }
static const char *const MARK = mark("HANGUP"), *const HELLO = mark("GREETS");
static struct { std::string in; bool open; QueueHandle_t q; } side[3];
static void pump(int p, int ms) {
  char b[512]; size_t have = 0; uart_get_buffered_data_len((uart_port_t)p, &have);
  const int r = uart_read_bytes((uart_port_t)p, b, have > sizeof b ? sizeof b : have ? have : 1, pdMS_TO_TICKS(ms));
  if (r > 0) side[p].in.append(b, r);
  uart_event_t e; while (xQueueReceive(side[p].q, &e, 0)) if (e.type == UART_FIFO_OVF || e.type == UART_BUFFER_FULL) Serial.printf("[emu] link %d LOST BYTES %d\n", p, e.type);
}
bool OpenRouterLink::connect() {
  const int p = portOf(this);
  uart_config_t c = {}; c.baud_rate = 5000000; c.data_bits = UART_DATA_8_BITS; c.stop_bits = UART_STOP_BITS_1; c.source_clk = UART_SCLK_DEFAULT;
  if (!uart_is_driver_installed((uart_port_t)p)) { uart_driver_install((uart_port_t)p, 32768, 0, 20, &side[p].q, 0); uart_param_config((uart_port_t)p, &c); uart_set_rx_full_threshold((uart_port_t)p, 1); }  // the emulator has no receive timeout
  auto &s = side[p];
  uart_write_bytes((uart_port_t)p, MARK, 12);
  const uint32_t t0 = millis();                 // everything before the echoed marker is stale
  size_t at; while ((at = s.in.rfind(HELLO)) == std::string::npos && millis() - t0 < 3000) { if (s.in.size() > 4000) s.in.erase(0, 2000); pump(p, 100); }
  pump(p, 50); at = s.in.rfind(HELLO);
  if (at == std::string::npos) return false;
  s.in.erase(0, at + 12); s.open = true;
  Serial.printf("[emu] link %d connected\n", p); return true;
}
int OpenRouterLink::read(char *b, size_t n) {
  const int p = portOf(this); auto &s = side[p];
  if (s.in.size() < 512) pump(p, s.in.empty() ? wait_ : 5);
  size_t k = s.in.find(MARK);
  if (k == 0) { s.open = false; return 0; }
  if (k == std::string::npos) { k = s.in.size(); const size_t m = s.in.rfind('\x01'); if (m != std::string::npos && m + 12 > k && !memcmp(MARK, s.in.data() + m, k - m)) k = m; }
  if (!k) return WAIT;
  if (k > n) k = n;
  memcpy(b, s.in.data(), k); s.in.erase(0, k); return k;
}
int OpenRouterLink::write(const char *b, size_t n) { const int p = portOf(this); return side[p].open ? uart_write_bytes((uart_port_t)p, b, n > 1024 ? 1024 : n) : -1; }
void OpenRouterLink::close() { side[portOf(this)].open = false; }
uint32_t OpenRouterLink::ms() { return millis(); }

static uint32_t heardSamples = 0;
extern "C" {
esp_err_t __wrap_i2s_new_channel(const i2s_chan_config_t *, i2s_chan_handle_t *, i2s_chan_handle_t *) { return ESP_OK; }
esp_err_t __wrap_i2s_channel_init_std_mode(i2s_chan_handle_t, const i2s_std_config_t *) { return ESP_OK; }
static volatile bool i2sOn = false;
esp_err_t __wrap_i2s_channel_enable(i2s_chan_handle_t) { i2sOn = true; return ESP_OK; }
esp_err_t __wrap_i2s_channel_disable(i2s_chan_handle_t) { i2sOn = false; return ESP_OK; }
static int naps = 0;
esp_err_t __wrap_esp_light_sleep_start() { naps++; if (i2sOn) Serial.println("[emu] BAD: nap with sound on"); vTaskDelay(pdMS_TO_TICKS(250)); return ESP_OK; }
void __wrap__ZN5board8powerOffEv() { Serial.printf("[emu] POWER OFF at %lu\n", (unsigned long)millis()); }
Charge __real__ZN5board9readPowerEv();
Charge __wrap__ZN5board9readPowerEv() {
#ifdef NAP_TEST
  Charge c; const uint32_t t = millis(); c.ok = c.battery = true; c.percent = 60; c.millivolts = 3900; c.usb = t > 45000 && t < 52000; c.state = c.usb ? Charge::Charging : Charge::Off; return c;
#else
  return __real__ZN5board9readPowerEv();
#endif
}
static bool amp = false;                        // follows pin 46
void __real_digitalWrite(uint8_t, uint8_t);
void __wrap_digitalWrite(uint8_t p, uint8_t v) { if (p == 46) amp = v; __real_digitalWrite(p, v); }
static int16_t room[1440]; static uint32_t roomIn = 0, roomAt = 0;   // sound reaches the mic 60 ms later, if the amplifier is on
static bool speech(uint32_t t) {                 // when somebody speaks, in ms
#ifdef FREE_TEST
  static const uint32_t S[][2] = {{8300, 10000}, {19000, 20500}, {25000, 26500}, {38500, 39500}, {49000, 51000}};
  for (auto &s : S) if (t >= s[0] && t < s[1]) return true;
  return false;
#else
  return t / 500 % 3;
#endif
}
esp_err_t __wrap_i2s_channel_read(i2s_chan_handle_t, void *d, size_t n, size_t *got, uint32_t) {
  static uint32_t t = 0; int16_t *p = (int16_t *)d; const float k = speech(millis()) ? 1 : .01f;
  for (size_t i = 0; i < n / 4; i++, t++) p[i * 2] = p[i * 2 + 1] = (int16_t)(3000 * sinf(t * .08f) * k) + (millis() - roomAt < 70 ? room[(roomIn + i) % 1440] : 0);
  *got = n; vTaskDelay(10); return ESP_OK;
}
esp_err_t __wrap_i2s_channel_write(i2s_chan_handle_t, const void *d, size_t n, size_t *s, uint32_t) {
#ifdef NO_SPEAKER
  const float k = .002f;
#else
  const float k = amp ? .2f : .002f;
#endif
  const int16_t *p = (const int16_t *)d;
  for (size_t i = 0; i < n / 4; i++) { room[roomIn % 1440] = (int16_t)(p[i * 2] * k); roomIn++; }
  roomAt = millis(); heardSamples += n / 4; *s = n; vTaskDelay(10); return ESP_OK;
}
bool __wrap__ZN5board10codecWriteEhh(uint8_t, uint8_t) { return true; }
bool __wrap__ZN5board9codecReadEhRh(uint8_t, uint8_t &v) { v = 0; return true; }
bool __wrap__ZN5board8hasTouchEv() { return true; }
bool __wrap__ZN5board12powerClickedEv() {        // off mid-answer at 6 s, on at 12 s
#if defined(FREE_TEST) || defined(TOUR_TEST) || defined(UPDATE_TEST) || defined(ROAM_TEST)
  return false;
#endif
  static int n = 0; const uint32_t t = millis();
#ifdef NAP_TEST
  static const uint32_t P[] = {20000, 28000, 40000, 60000, 64000};
  if (n < 5 && t > P[n]) { n++; Serial.printf("[emu] %lu PWR, %d naps so far\n", (unsigned long)t, naps); return true; }
  return false;
#endif
  if ((n == 0 && t > 6000) || (n == 1 && t > 12000)) { n++; Serial.printf("[emu] PWR\n"); return true; }
  return false;
}
bool __wrap__ZN5board11bootPressedEv() { return false; }
bool __real__ZN6portal4loadER8Settings(Settings &s);
bool __wrap__ZN6portal4loadER8Settings(Settings &s) {
#ifdef SETTINGS_TEST                            // real flash: save on the first start, then expect it to stay
  const bool had = __real__ZN6portal4loadER8Settings(s);
  Serial.printf("[emu] settings %s: %s / %s / %s / %s, setup network %s\n", had ? "FOUND" : "none", s.ssid.c_str(), s.pass.c_str(), s.key.c_str(), s.voice.c_str(), s.ap.c_str()); Serial.printf("[emu] models: speak %s, hear %s, zh %s / %s\n", s.speak.c_str(), s.hear.c_str(), s.zhSpeak.c_str(), s.zhVoice.c_str());
  if (!had) { s.ssid = "Home net"; s.pass = "p w"; s.key = "sk-or-test"; s.speak = "hexgrad/kokoro-82m"; s.voice = "af_heart"; s.ap = "12345678"; portal::store(s); }
  return true;
#endif
#ifdef LOOK_TEST
  s.look = LOOK_TEST == 1 ? "eye" : LOOK_TEST == 2 ? "pet" : LOOK_TEST == 3 ? "holo" : "ape";
#endif
  s.ssid = "emu"; s.key = "sk-or-test"; s.speak = "hexgrad/kokoro-82m"; s.voice = "af_heart";
#ifdef ROAM_TEST
  s.ssid = "Home net"; s.pass = "p1"; s.nets = "Cafe\tp3\nHotel\tp2\n";
#endif
#ifdef LIVE_GONE
  s.live = "gone/live";
#elif defined(LIVE_DROP)
  s.live = "drop/live";
#endif
  return true; }
// Script: ask, wait for the answer; ask, interrupt with a new question; tap to stop; swipe for volume.
bool __wrap__ZN5board9readTouchERfS0_(float &x, float &y) {
  static const struct { uint32_t from, to; const char *what; float move, x = 180, y = 300, side = 0; } S[] = {
#ifdef NO_WIFI_TEST
      {30000, 30100, "tap: offline", 0},
#elif defined(ROAM_TEST)
      {16000, 16300, "swipe left: settings", 0, 260, 200, -160}, {17000, 17100, "tap: Wi-Fi", 0, 100, 110}, {21000, 21100, "tap: Cafe", 0, 100, 250}, {38000, 38100, "tap: Stranger", 0, 100, 320}, {40000, 40100, "tap: use my phone", 0, 180, 390},
#elif defined(UPDATE_TEST)
      {45000, 45300, "swipe left: settings", 0, 260, 200, -160}, {47000, 47100, "tap: first row", 0, 100, 110}, {49000, 49100, "tap: button", 0, 180, 390},
#elif defined(NAP_TEST)
      {8000, 10000, "hold: question 1", 0}, {22000, 22500, "touch while dark: must be ignored", 0}, {28300, 30500, "hold: question right after waking", 0}, {33000, 33300, "swipe right: history", 0, 100, 200, 160},
#elif defined(TOUR_TEST)
      {15000, 17500, "hold: question", 0}, {25000, 25300, "swipe right: history", 0, 100, 200, 160}, {28000, 28300, "swipe: back", 0, 100, 200, 160},
      {29000, 29300, "swipe left: settings", 0, 260, 200, -160}, {30000, 30100, "tap: chat", 0, 100, 266}, {38000, 38100, "tap: 2nd model", 0, 100, 170},
      {38500, 38800, "scroll", 250, 100, 420}, {39400, 39500, "tap: clock", 0, 100, 160}, {40000, 40100, "tap: by hand", 0, 100, 170}, {41000, 41100, "tap: hour up", 0, 90, 110}, {42000, 42100, "tap: save", 0, 180, 390},
      {42500, 42800, "scroll", 250, 100, 420}, {43400, 43500, "tap: clock", 0, 100, 160}, {44000, 44100, "tap: Tokyo", 0, 100, 240}, {45000, 45100, "tap: hands-free", 0, 100, 186}, {52000, 52300, "swipe: back", 0, 100, 200, 160}, {53000, 53300, "swipe: back", 0, 100, 200, 160},
#else
#ifdef FREE_TEST
      {8000, 8100, "tap: start hands-free", 0}, {23000, 23100, "tap: stop the answer", 0}, {36500, 36600, "tap: end", 0}, {41000, 41100, "tap: start", 0}, {43000, 43100, "tap: end", 0}, {48500, 51200, "hold: question", 0}, {61000, 61100, "tap: start, then silence", 0}
#else
      {2000, 4500, "hold: question 1", 0}, {9000, 11000, "touch while off: must be ignored", 0}, {15000, 17000, "hold: question 2", 0}, {18500, 20500, "hold: question 3 interrupts", 0},
      {25500, 25600, "tap: stop", 0}, {28000, 28500, "swipe up: volume", 120}, {30000, 30100, "tap: hint", 0}, {31000, 33000, "hold: question 4", 0}
#endif
#endif
  };
  static int said = -1; static uint32_t shown = 0;
  const uint32_t t = millis();
  if (t - shown > 3000) { shown = t; Serial.printf("[emu] %lu ms, played %lu samples\n", (unsigned long)t, (unsigned long)heardSamples); }
  for (int i = 0; i < (int)(sizeof S / sizeof *S); i++) if (t >= S[i].from && t < S[i].to) {
    if (said != i) { said = i; Serial.printf("[emu] %s\n", S[i].what); }
    { const float k = (float)(t - S[i].from) / (S[i].to - S[i].from); x = S[i].x + S[i].side * k; y = S[i].y - S[i].move * k; } return true;
  }
  return false;
}
}
