// Emulator build only: the emulator has no radio, so the sketch sees one that is always joined.
#include <WiFi.h>
struct FakeWiFi { 
#ifdef NAP_TEST                                  // off and on again, 1.5 s to join
  uint32_t since = 1; void begin(const char *, const char *, int c = 0, const uint8_t * = nullptr) { since = millis() | 1; Serial.printf("[emu] Wi-Fi joins%s\n", c ? " quickly" : ""); }
  void disconnect() { since = 0; } void mode(wifi_mode_t m) { Serial.printf("[emu] Wi-Fi mode %d\n", m); if (!m) since = 0; } wl_status_t status() { return since && millis() - since > 1500 ? WL_CONNECTED : WL_DISCONNECTED; }
#elif defined(ROAM_TEST)
  wl_status_t status() { return on ? WL_CONNECTED : WL_DISCONNECTED; }
#else
  wl_status_t status() { return WL_CONNECTED; }
#endif
  IPAddress localIP() { return IPAddress(10, 0, 0, 2); } int RSSI() { return -50; }
#ifdef ROAM_TEST                                 // the main network is out of reach, "Hotel" is not
  bool on = false; uint32_t scanAt = 0;
  void begin(const char *s, const char *p, int = 0, const uint8_t * = nullptr) { on = !strcmp(s, "Hotel") && p && !strcmp(p, "p2"); }
  void disconnect() { on = false; }
  int scanNetworks(bool) { scanAt = millis(); return -1; } int scanComplete() { return millis() - scanAt > 2000 ? 3 : -1; } void scanDelete() {}
  String SSID(int i) { return i == 0 ? "Cafe" : i == 1 ? "Hotel" : "Stranger"; } int RSSI(int i) { return i == 0 ? -80 : i == 1 ? -60 : -20; }
#else
#ifndef NAP_TEST
  void begin(const char *, const char *, int = 0, const uint8_t * = nullptr) {} void disconnect() {}
#endif
  int scanNetworks(bool) { return 0; } int scanComplete() { return 0; } void scanDelete() {} String SSID(int) { return ""; } int RSSI(int) { return 0; }
#endif
#ifndef NAP_TEST
  void mode(wifi_mode_t) {}
#endif
  String SSID() { return "emu"; } uint8_t *BSSID() { static uint8_t b[6] = {1}; return b; } int channel() { return 6; }
  void persistent(bool) {} void setAutoReconnect(bool) {} void setSleep(bool) {} };
static FakeWiFi fakeWiFi;
#define WiFi fakeWiFi
