#include "portal.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_partition.h>
#include <esp_random.h>
#include <qrcode.h>

#include "known.h"

namespace portal {

static WebServer web(80);
static DNSServer dns;
static Settings cur;
static String apName, apPass, networks;
static std::vector<uint8_t> code;
static int codeSize = 0;
static uint32_t restartAt = 0;
static std::string wanted;                      // the network that was tapped on the orb, whose password is missing

// ---- Saved settings ------------------------------------------------------------------
// They live in the usual settings area (NVS). Flashing the full image wipes that area,
// so a copy sits near the end of the flash, where no image of ours reaches.
struct Item { const char *name; std::string Settings::*value; };
static const Item ITEMS[] = {{"ssid", &Settings::ssid}, {"pass", &Settings::pass}, {"key", &Settings::key},
                             {"chat", &Settings::chat}, {"hear", &Settings::hear}, {"speak", &Settings::speak},
                             {"voice", &Settings::voice}, {"prompt", &Settings::prompt},
                             {"ap", &Settings::ap}, {"zhspeak", &Settings::zhSpeak}, {"zhvoice", &Settings::zhVoice},
                             {"live", &Settings::live}, {"livevoice", &Settings::liveVoice}, {"nets", &Settings::nets},
                             {"clock", &Settings::clock}, {"keep", &Settings::keep}, {"wifi", &Settings::wifi}, {"look", &Settings::look}};     // the order is part of the copy's format: only append
static constexpr uint8_t COUNT = sizeof ITEMS / sizeof *ITEMS;
static constexpr uint32_t MAGIC = 0x3142524F;   // "ORB1"
static constexpr size_t COPY_SIZE = 16384;

static bool complete(const Settings &s) { return !s.ssid.empty() && !s.key.empty(); }

static const esp_partition_t *copyArea(size_t &at) {
  const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, nullptr);
  if (!p || p->size < COPY_SIZE) return nullptr;
  at = p->size - COPY_SIZE;
  return p;
}

// Values that equal the default are left out, so that a later firmware can improve them.
static std::string pack(const Settings &s) {
  const Settings def;
  std::string b(1, s.search ? 1 : 0);
  for (uint8_t i = 0; i < COUNT; i++) {
    const std::string &v = s.*ITEMS[i].value;
    if (v == def.*ITEMS[i].value) continue;
    b += (char)i; b += (char)(v.size() & 255); b += (char)(v.size() >> 8);
    b += v;
  }
  return b;
}
static bool unpack(const std::string &b, Settings &s) {
  if (b.empty()) return false;
  s.search = b[0];
  for (size_t p = 1; p < b.size();) {
    if (p + 3 > b.size()) return false;
    const uint8_t i = b[p];
    const size_t n = (uint8_t)b[p + 1] | (uint8_t)b[p + 2] << 8;
    if (i >= COUNT || p + 3 + n > b.size()) return false;
    s.*ITEMS[i].value = b.substr(p + 3, n);
    p += 3 + n;
  }
  return true;
}
static uint32_t checksum(const std::string &b) {
  uint32_t h = 2166136261u;
  for (uint8_t c : b) h = (h ^ c) * 16777619u;
  return h;
}

// The history sits just before that copy.
Diary::Flash diaryFlash() {
  size_t end = 0;
  const esp_partition_t *p = copyArea(end);
  if (!p || end < Diary::BYTES) return {[](size_t, void *, size_t) { return false; }, [](size_t, const void *, size_t) { return false; }, [](size_t, size_t) { return false; }};
  const size_t at = end - Diary::BYTES;
  return {[=](size_t a, void *to, size_t n) { return esp_partition_read(p, at + a, to, n) == ESP_OK; },
          [=](size_t a, const void *from, size_t n) { return esp_partition_write(p, at + a, from, n) == ESP_OK; },
          [=](size_t a, size_t n) { return esp_partition_erase_range(p, at + a, n) == ESP_OK; }};
}

static bool readCopy(std::string &b) {
  size_t at;
  uint32_t h[3];
  const esp_partition_t *p = copyArea(at);
  if (!p || esp_partition_read(p, at, h, sizeof h) != ESP_OK || h[0] != MAGIC || h[1] > COPY_SIZE - sizeof h) return false;
  b.resize(h[1]);
  return esp_partition_read(p, at + sizeof h, &b[0], b.size()) == ESP_OK && checksum(b) == h[2];
}
static bool writeCopy(const std::string &b) {
  size_t at;
  const esp_partition_t *p = copyArea(at);
  if (!p || b.size() + 12 > COPY_SIZE || esp_partition_erase_range(p, at, COPY_SIZE) != ESP_OK) return false;
  const uint32_t h[3] = {MAGIC, (uint32_t)b.size(), checksum(b)};
  return esp_partition_write(p, at + sizeof h, b.data(), b.size()) == ESP_OK && esp_partition_write(p, at, h, sizeof h) == ESP_OK;
}

static Settings readMain() {
  Settings s;
  Preferences p;
  p.begin("voiceorb", true);
  for (auto &i : ITEMS) if (p.isKey(i.name)) s.*i.value = p.getString(i.name).c_str();
  s.search = p.getBool("search", false);
  p.end();
  return s;
}
static bool writeMain(const Settings &s) {
  const Settings def;
  Preferences p;
  p.begin("voiceorb", false);
  for (auto &i : ITEMS) {
    if (s.*i.value == def.*i.value) { if (p.isKey(i.name)) p.remove(i.name); }
    else p.putString(i.name, (s.*i.value).c_str());
  }
  p.putBool("search", s.search);
  p.end();
  return pack(readMain()) == pack(s);           // read back what was written
}

bool store(const Settings &s) {
  const bool main = writeMain(s), copy = writeCopy(pack(s));
  Serial.printf("settings: saved %s, copy %s\n", main ? "ok" : "FAILED", copy ? "ok" : "FAILED");
  return main || copy;
}

void forget() {
  Preferences p;
  p.begin("voiceorb", false);
  p.clear();
  p.end();
  size_t at;
  if (const esp_partition_t *a = copyArea(at)) esp_partition_erase_range(a, at, COPY_SIZE);
  diaryFlash().erase(0, Diary::BYTES);
}

bool load(Settings &s) {
  s = readMain();
  std::string copy;
  Settings old;
  const bool have = readCopy(copy) && unpack(copy, old);
  if (s.ap.empty() && have) s.ap = old.ap;
  if (complete(s)) {
    if (!have || copy != pack(s)) Serial.printf("settings: copy refreshed, %s\n", writeCopy(pack(s)) ? "ok" : "FAILED");
    return true;
  }
  if (!have || !complete(old)) return false;
  Serial.println("settings: wiped, restored from the copy");
  s = old;
  writeMain(s);
  return true;
}

static String esc(const std::string &s) {
  String o;
  for (char c : s) {
    if (c == '&') o += "&amp;"; else if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;"; else o += c;
  }
  return o;
}

static const char HEAD[] = R"(<!doctype html><html lang=en><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1"><title>Voice Orb</title><style>
:root{color-scheme:dark}body{margin:0;background:#07080c;color:#eceef4;font:17px/1.45 -apple-system,system-ui,sans-serif}main{max-width:26rem;margin:auto;padding:1.5rem 1.25rem 3rem}
h1{font-size:1.6rem;margin:.2rem 0 .3rem}p{color:#a7adbd;margin:.2rem 0 1rem}label{display:block;margin:1.1rem 0 .35rem;font-weight:600}small{display:block;color:#a7adbd;margin-top:.35rem}
input:not([type=checkbox]),textarea{box-sizing:border-box;width:100%;padding:.8rem;border:1px solid #333a4d;border-radius:.7rem;background:#12151f;color:inherit;font:inherit}
input:focus,textarea:focus{outline:2px solid #3fd0b0;border-color:transparent}summary{margin:1.6rem 0 .2rem;color:#7fe3cd}button{width:100%;margin-top:1.8rem;padding:.95rem;border:0;border-radius:.7rem;background:#3fd0b0;color:#04110e;font:inherit;font-weight:600}
.c{display:flex;gap:.6rem;align-items:center;font-weight:400}.c input{width:1.3rem;height:1.3rem}.e{background:#e0605a}</style><main>)";

static void field(String &h, const char *name, const char *label, const std::string &value, const char *help, const char *more = "") {
  h += String("<label for=") + name + ">" + label + "</label><input id=" + name + " name=" + name + " value=\"" + esc(value) +
       "\" autocapitalize=off autocorrect=off spellcheck=false " + more + ">";
  if (*help) h += String("<small>") + help + "</small>";
}

static void page() {
  String h;
  h.reserve(8000);
  h += HEAD;
  h += "<h1>Set up your Voice Orb</h1><p>Kept on the board, also when it restarts or gets an update.</p><form method=post action=/save>";
  field(h, "ssid", "Wi-Fi name", cur.ssid, "2.4 GHz only. On an iPhone hotspot, turn on Maximize Compatibility.", "list=nets required maxlength=32");
  h += "<datalist id=nets>" + networks + "</datalist>";
  const bool hasPass = !cur.pass.empty(), hasKey = !cur.key.empty();
  field(h, "pass", "Wi-Fi password", "", cur.ssid == wanted && hasPass ? "The saved one was not accepted. Type it again." : hasPass ? "&#10003; Already saved. Only type one for a new network." : "",
        hasPass ? "type=password maxlength=63 placeholder=Saved" : "type=password maxlength=63");
  const std::vector<Net> nets = unpackNets(cur.nets);
  if (!nets.empty()) {
    h += "<label>Other networks it knows</label><small>It joins whichever is in reach, the strongest first. Tick one to remove it.</small>";
    for (size_t i = 0; i < nets.size(); i++) h += "<label class=c><input type=checkbox name=drop" + String((int)i) + " value=1>" + esc(nets[i].ssid) + "</label>";
  }
  const bool asked = !wanted.empty() && wanted != cur.ssid;
  h += String("<details") + (asked ? " open" : "") + "><summary>Add more Wi-Fi networks</summary><small>Home, work, a phone hotspot: it joins whichever is in reach, the strongest first. Up to 8 in all.</small>";
  for (int i = 0; i < 3; i++) {
    const String n(i);
    h += "<label>Name</label><input name=addssid" + n + (asked && !i ? " value=\"" + esc(wanted) + "\"" : String("")) + " list=nets maxlength=32 autocapitalize=off autocorrect=off spellcheck=false>"
         "<label>Password</label><input name=addpass" + n + " type=password maxlength=63>";
  }
  h += "</details>";
  const String tail = hasKey && cur.key.size() > 12 ? " (ends in " + esc(cur.key.substr(cur.key.size() - 4)) + ")" : String("");
  field(h, "key", "OpenRouter key", "", hasKey ? ("&#10003; Already saved" + tail + ". Only type one to replace it.").c_str()
                                               : "Starts with sk-or-. Make one at openrouter.ai/settings/keys, with a credit limit.",
        hasKey ? "type=password maxlength=200 placeholder=Saved" : "type=password required maxlength=200");
  h += "<details><summary>Models and personality</summary>";
  field(h, "live", "Hands-free model", cur.live, "Listens and speaks over one live connection, which is fastest. Type off to use the models below instead.", "maxlength=100");
  field(h, "livevoice", "Hands-free voice", cur.liveVoice, "Leave empty for the model's usual voice. OpenAI: marin, cedar and more.", "maxlength=100");
  field(h, "chat", "Chat model", cur.chat, "Any chat model on openrouter.ai/models.", "maxlength=100");
  field(h, "hear", "Speech to text model", cur.hear, "", "maxlength=100");
  field(h, "speak", "Voice model", cur.speak, "Must support PCM sound.", "maxlength=100");
  field(h, "voice", "Voice", cur.voice, "Each model has its own names. Gemini: Kore, Puck, Zephyr and more. Kokoro: af_heart and more.", "maxlength=100");
  field(h, "zhspeak", "Voice model for Chinese", cur.zhSpeak, "Used for Chinese text. Gemini 3.8 lists Cantonese and Mandarin.", "maxlength=100");
  field(h, "zhvoice", "Voice for Chinese", cur.zhVoice, "", "maxlength=100");
  h += "<label for=prompt>Personality</label><textarea id=prompt name=prompt rows=7 maxlength=1500>" + esc(cur.prompt) + "</textarea>";
  h += String("<label class=c><input type=checkbox name=search value=1") + (cur.search ? " checked" : "") + ">Let it search the web (costs extra per search)</label>";
  h += "</details><button>Save and start</button></form>";
  if (complete(cur)) h += "<details><summary>Erase my settings</summary><p>Removes the Wi-Fi, key and history, for when you give the board away.</p>"
                          "<form method=post action=/forget><button class=e>Erase everything</button></form></details>";
  h += "</main>";
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "text/html", h);
}

static void done(int status, const char *title, const char *text) {
  web.send(status, "text/html", String(HEAD) + "<h1>" + title + "</h1><p>" + text + "</p></main>");
  if (status == 200) restartAt = millis() + 1500;
}

static void save() {
  auto arg = [](const char *n) { String v = web.arg(n); v.trim(); v.replace("\r\n", "\n"); return std::string(v.c_str()); };
  Settings s = cur;
  size_t dropped = 0;
  const Settings def;
  std::string ssid = web.arg("ssid").c_str();
  if (arg("ssid") == cur.ssid) ssid = cur.ssid;           // phone keyboards like to add a space
  const std::string pass = web.arg("pass").c_str(), key = arg("key");
  std::vector<Net> keep;
  for (auto &n : unpackNets(s.nets)) if (!web.hasArg(("drop" + std::to_string(keep.size() + dropped)).c_str())) keep.push_back(n); else dropped++;
  s.nets = packNets(keep);
  if (!ssid.empty()) switchNet(s.ssid, s.pass, s.nets, ssid, pass);     // the old network stays known
  for (int i = 2; i >= 0; i--) {
    const std::string n = std::to_string(i);
    addNet(s.ssid, s.pass, s.nets, web.arg(("addssid" + n).c_str()).c_str(), web.arg(("addpass" + n).c_str()).c_str());
  }
  if (!wanted.empty() && (s.ssid == wanted || s.nets.find(wanted + "\t") != std::string::npos)) s.wifi = wanted;     // and join it first
  if (!key.empty()) s.key = key;
  if (!complete(s)) { web.sendHeader("Location", "/"); web.send(303); return; }
  for (int i : {3, 4, 5, 6, 7, 9, 10, 11, 12}) {                  // models, voices and personality
    if (!web.hasArg(ITEMS[i].name)) continue;
    std::string v = arg(ITEMS[i].name);
    if (v.empty() && ITEMS[i].value != &Settings::voice && ITEMS[i].value != &Settings::liveVoice) v = def.*ITEMS[i].value;
    s.*ITEMS[i].value = v;
  }
  s.search = web.arg("search") == "1";
  if (store(s)) done(200, "Saved", "The orb is restarting. When its screen says Tap to chat, you are done.");
  else done(500, "Could not save", "The board's memory refused the settings. Restart it and try again.");
}

static void erase() {
  forget();
  done(200, "Erased", "The board no longer holds your Wi-Fi or key.");
}

static void encode(const char *text) {
  esp_qrcode_config_t c = {};
  c.max_qrcode_version = 6;
  c.qrcode_ecc_level = ESP_QRCODE_ECC_MED;
  c.display_func = [](esp_qrcode_handle_t q) {
    codeSize = esp_qrcode_get_size(q);
    code.resize(codeSize * codeSize);
    for (int i = 0; i < codeSize * codeSize; i++) code[i] = esp_qrcode_get_module(q, i % codeSize, i / codeSize);
  };
  esp_qrcode_generate(&c, text);
}

void begin(const Settings &now) {
  cur = now;
  Preferences p;
  p.begin("voiceorb", false);
  if (p.isKey("wanted")) { wanted = p.getString("wanted").c_str(); p.remove("wanted"); }
  p.end();
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  const int n = WiFi.scanNetworks();
  for (int i = 0; i < n && i < 20; i++)
    if (WiFi.SSID(i).length()) networks += "<option value=\"" + esc(WiFi.SSID(i).c_str()) + "\">";
  WiFi.scanDelete();

  char b[24];
  snprintf(b, sizeof b, "VoiceOrb-%04X", (unsigned)(ESP.getEfuseMac() >> 32 & 0xFFFF));
  apName = b;
  WiFi.mode(WIFI_AP);                           // radio on first: it feeds the random numbers
  if (cur.ap.size() < 8) {                      // made once per board, so that phones can remember it
    snprintf(b, sizeof b, "%08lu", (unsigned long)(esp_random() % 100000000UL));
    cur.ap = b;
    store(cur);
  }
  apPass = cur.ap.c_str();
  WiFi.softAP(apName, apPass);
  dns.start(53, "*", WiFi.softAPIP());          // every address leads to the page, so phones open it by themselves
  web.on("/", HTTP_GET, page);
  web.on("/save", HTTP_POST, save);
  web.on("/forget", HTTP_POST, erase);
  web.onNotFound([] { web.sendHeader("Location", "http://192.168.4.1/"); web.send(302, "text/plain", ""); });
  web.begin();
}

void show(ui::View &v) {
  static int step = -1;
  const int want = WiFi.softAPgetStationNum() > 0;
  if (want != step) {
    step = want;
    encode(step ? "http://192.168.4.1/" : ("WIFI:T:WPA;S:" + apName + ";P:" + apPass + ";;").c_str());
  }
  v.mode = ui::Mode::Setup;
  v.code = code;
  v.codeSize = codeSize;
  v.caption = restartAt ? "Restarting" : step ? "Now fill in the page on your phone" : "Scan to join, then a page opens";
  v.note = step ? "No page? Scan this, or open\n192.168.4.1" : ("Wi-Fi: " + apName + "\nPassword: " + apPass).c_str();
}

void loop() {
  dns.processNextRequest();
  web.handleClient();
  if (restartAt && (int32_t)(millis() - restartAt) > 0) ESP.restart();
}

}  // namespace portal
