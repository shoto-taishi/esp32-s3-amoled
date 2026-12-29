// Emulator build only: the emulator has no radio, so the sketch sees one that is always joined.
#include <WiFi.h>
struct FakeWiFi { wl_status_t status() { return WL_CONNECTED; } IPAddress localIP() { return IPAddress(10, 0, 0, 2); } int RSSI() { return -50; }
  void persistent(bool) {} void mode(wifi_mode_t) {} void setAutoReconnect(bool) {} void setSleep(bool) {} void begin(const char *, const char *) {} };
static FakeWiFi fakeWiFi;
#define WiFi fakeWiFi
