#include "update.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>

#include "net.h"
#include "openrouter.h"
#include "release.h"
#include "version.h"

// A new version is written, but not trusted: the start-up code marks it as on trial. If it crashes,
// loses power or does not prove itself in time, the next start is the old version again.
extern "C" bool verifyRollbackLater() { return true; }     // or else the Arduino core approves it unseen

namespace update {

static const char HOST[] = "raw.githubusercontent.com";
#ifndef UPDATE_LIST
#define UPDATE_LIST "/shoto-taishi/esp32-s3-amoled/main/voice-orb/VoiceOrb-update.txt"
#endif
#ifndef TRIAL_MS
#define TRIAL_MS (4 * 60 * 1000)
#endif
// The other half of this key signs each version. It is not in the repository.
static const uint8_t KEY[] = {
#include "update_key.h"
};

static SemaphoreHandle_t lock = xSemaphoreCreateMutex();
static Info now;
#define TEXT_(x) #x
#define TEXT(x) TEXT_(x)
static const char MARK[] = "ORB-BUILD=" TEXT(ORB_BUILD) ";";            // host/release.py looks for this
static Release found;
static volatile bool trial = false;
static TaskHandle_t guard = nullptr;
static std::string word;

template <class F> static void set(F f) { xSemaphoreTake(lock, portMAX_DELAY); f(now); xSemaphoreGive(lock); }
Info info() { Info i; set([&](Info &n) { i = n; }); return i; }

static int saved(const char *name) { Preferences p; p.begin("orbupdate", false); const int v = p.getInt(name, 0); p.end(); return v; }
static void save(const char *name, int v) { Preferences p; p.begin("orbupdate", false); if (v) p.putInt(name, v); else p.remove(name); p.end(); }

static void trialTask(void *) {
  if (!ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(TRIAL_MS))) {
    Serial.println("update: this version did not prove itself, going back");
    delay(50);
    esp_ota_mark_app_invalid_rollback_and_reboot();
    trial = false;                              // still here: there is no other version to go back to
  }
  guard = nullptr;
  vTaskDelete(nullptr);
}

void begin() {
  esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
  const esp_partition_t *here = esp_ota_get_running_partition();
  esp_ota_get_state_partition(here, &st);
  trial = st == ESP_OTA_IMG_PENDING_VERIFY;
  const int trying = saved("trying");
  Serial.printf("update: %s version %d in %s, slot of %u KB%s\n", MARK, BUILD, here->label, (unsigned)(here->size / 1024), trial ? ", on trial" : "");
  if (trial) xTaskCreatePinnedToCore(trialTask, "trial", 4096, nullptr, 20, &guard, 0);     // above all others, so that nothing can hold it up
  else if (trying) {
    if (trying > BUILD) {
      save("failed", trying);
      word = "Version " + std::to_string(trying) + " did not work, so version " + std::to_string(BUILD) + " is back.";
      Serial.printf("update: %s\n", word.c_str());
    }
    save("trying", 0);
  }
}
bool onTrial() { return trial; }

void prove() {
  if (!trial) return;
  if (esp_ota_mark_app_valid_cancel_rollback() != ESP_OK) return;
  trial = false;
  if (guard) xTaskNotifyGive(guard);
  save("trying", 0);
  save("failed", 0);
  word = "Updated to version " + std::to_string(BUILD);
  Serial.println("update: this version works, kept");
}
std::string news() { std::string w; w.swap(word); return w; }

static bool genuine(const std::string &text, const Release &r) {
  const std::string sig = unbase64(r.sig, 0, r.sig.size());
  uint8_t sha[32];
  if (mbedtls_sha256((const uint8_t *)text.data(), r.signedBytes, sha, 0)) return false;
  mbedtls_pk_context k;
  mbedtls_pk_init(&k);
  const bool ok = !mbedtls_pk_parse_public_key(&k, KEY, sizeof KEY) &&
                  !mbedtls_pk_verify(&k, MBEDTLS_MD_SHA256, sha, sizeof sha, (const uint8_t *)sig.data(), sig.size());
  mbedtls_pk_free(&k);
  return ok;
}

static bool failed(const char *why) {
  Serial.printf("update: %s\n", why);
  set([&](Info &n) { n.state = State::Failed; n.trouble = why; });
  return false;
}

static OpenRouterLink link(HOST);

bool check() {
  set([](Info &n) { n.state = State::Checking; n.trouble.clear(); });
  Http *http = new Http(link);
  const int st = http->request("GET", UPDATE_LIST, "", 0, nullptr, nullptr, 15000);
  const std::string text = st ? http->readAll(4097) : "";
  http->close();
  delete http;
  Serial.printf("update: list %d, %u bytes\n", st, (unsigned)text.size());
  if (!st) return failed("GitHub did not answer. Check the Wi-Fi.");
  if (st == 404) { set([](Info &n) { n.state = State::None; }); return true; }        // nothing was ever published
  if (st != 200) return failed("GitHub is busy. Try again later.");
  Release r;
  if (!r.read(text) || !genuine(text, r)) return failed("The update is not signed by its maker, so it was left alone.");
  const esp_partition_t *to = esp_ota_get_next_update_partition(nullptr);
  if (r.build > BUILD && (!to || r.size > to->size)) return failed("The next version is too big for this memory layout. It needs a cable once.");
  found = r;
  const bool again = saved("failed") == r.build;
  set([&](Info &n) { n.state = r.build > BUILD ? State::Ready : State::None; n.build = r.build; n.about = r.about; n.failedBefore = again; });
  Serial.printf("update: version %d is %s\n", r.build, r.build > BUILD ? "ready" : "not newer");
  return true;
}

void install(const std::function<void()> &beforeRestart) {
  const Release r = found;
  const esp_partition_t *to = esp_ota_get_next_update_partition(nullptr);
  if (r.build <= BUILD || !to || r.size > to->size || trial) { failed("There is nothing to install."); return; }
  set([](Info &n) { n.state = State::Loading; n.progress = 0; n.trouble.clear(); });
  Serial.printf("update: version %d into %s\n", r.build, to->label);
  const uint32_t t0 = millis();
  esp_ota_handle_t h = 0;
  if (esp_ota_begin(to, OTA_WITH_SEQUENTIAL_WRITES, &h) != ESP_OK) { failed("The memory refused the update."); return; }
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts(&sha, 0);
  Http *http = new Http(link);
  constexpr size_t PIECE = 4096;
  uint8_t *buf = (uint8_t *)malloc(PIECE);
  size_t done = 0, have = 0;
  bool bad = !buf;
  const char *why = "The Wi-Fi dropped. Your version is unchanged. Try again.";
  for (int tries = 0; tries < 6 && done + have < r.size && !bad; tries++) {     // goes on where it stopped
    if (tries) { Serial.printf("update: again from %u\n", (unsigned)(done + have)); delay(1000 * tries); }
    const size_t from = done + have;
    http->from(from);
    const int st = http->request("GET", r.path, "", 0, nullptr, nullptr, 15000);
    if (st == 404) { why = "The update is not on GitHub yet. Try again later."; break; }
    if (st != (from ? 206 : 200)) { http->close(); continue; }
    int n;
    while (done + have < r.size && (n = http->read(buf + have, min(PIECE - have, r.size - done - have))) > 0) {
      have += n;
      if (have < PIECE && done + have < r.size) continue;
      mbedtls_sha256_update(&sha, buf, have);
      if (esp_ota_write(h, buf, have) != ESP_OK) { bad = true; why = "The memory refused the update."; break; }
      done += have;
      have = 0;
      tries = 0;
      set([&](Info &i) { i.progress = (float)done / r.size; });
    }
    http->close();
  }
  http->close();
  delete http;
  free(buf);
  uint8_t got[32] = {};
  mbedtls_sha256_finish(&sha, got);
  mbedtls_sha256_free(&sha);
  if (bad || done != r.size) { esp_ota_abort(h); failed(why); return; }
  if (memcmp(got, r.sha, sizeof got)) { esp_ota_abort(h); failed("The download was damaged. Your version is unchanged. Try again."); return; }
  if (esp_ota_end(h) != ESP_OK) { failed("The download is not a proper version. Yours is unchanged."); return; }
  Serial.printf("update: %u bytes in %lu ms, all correct\n", (unsigned)done, (unsigned long)(millis() - t0));
  save("trying", r.build);
  if (esp_ota_set_boot_partition(to) != ESP_OK) { save("trying", 0); failed("The memory refused the update."); return; }
  set([](Info &n) { n.state = State::Restarting; n.progress = 1; });
  if (beforeRestart) beforeRestart();
  delay(1500);
  ESP.restart();
}

}  // namespace update
