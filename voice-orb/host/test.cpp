// Runs the board's own request, reply and audio code on a computer against mock.js.
#include <arpa/inet.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "../VoiceOrb/live.h"
#include "openrouter.h"
#include "speech.h"
#include <algorithm>
#include "charger.h"
#include "clock.h"
#include "diary.h"
#include "known.h"
#include "perf.h"
#include "picker.h"
#include "release.h"
#include "usage.h"
static int bad = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)
struct Tcp : Transport {
  int fd = -1, connects = 0; bool tiny = false;
  bool connect() override {
    connects++; fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(8099); a.sin_addr.s_addr = htonl(0x7F000001);
    if (::connect(fd, (sockaddr *)&a, sizeof a)) return false;
    fcntl(fd, F_SETFL, O_NONBLOCK); return true;
  }
  int read(char *b, size_t n) override { pollfd p = {fd, POLLIN, 0}; if (!poll(&p, 1, 100)) return WAIT; if (tiny) n = 1 + rand() % 7; int r = recv(fd, b, n, 0); return r < 0 ? -1 : r; }
  int write(const char *b, size_t n) override { pollfd p = {fd, POLLOUT, 0}; if (!poll(&p, 1, 100)) return WAIT; int r = ::send(fd, b, n, MSG_NOSIGNAL); return r < 0 ? -1 : r; }
  void close() override { ::close(fd); fd = -1; }
  uint32_t ms() override { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }
  std::string host() override { return "localhost"; }
};
static std::vector<std::string> cutAll(const std::string &s, size_t step) {
  Chunker c; std::vector<std::string> o; std::string x;
  for (size_t i = 0; i < s.size(); i += step) { c.add(s.substr(i, step)); while (c.next(x, false)) o.push_back(x); }
  while (c.next(x, true)) o.push_back(x);
  return o;
}
// A pretend AXP2101, and a pretend voice.
struct Pmic {                                    // a pretend power chip
  uint8_t r[256] = {}; int writes = 0;
};
static uint32_t spoken(Vad &v, float level, int ms, float noise, int &done) {     // feeds a tone in noise
  static uint32_t t = 0; uint32_t began = 0;
  for (int k = 0; k < ms / 10; k++) {
    int16_t b[240];
    for (int i = 0; i < 240; i++, t++) b[i] = (int16_t)(300 + level * sinf(t * .05f) + noise * (rand() % 2001 - 1000) / 1000.0f);
    const auto s = v.run(b, 240);
    if (s == Vad::Talking && !began) began = k * 10 + 10;
    if (s == Vad::Done) { done++; v.restart(); }
  }
  return began;
}
static void more(Tcp &, Http &h) {
  Cancel no = [] { return false; }; std::string e, got;
  auto sink = [](const int16_t *, size_t) { return true; };
  History past; past.add("user", "hi");
  { // a country where OpenAI, Google and Anthropic are closed
    Settings k; k.key = "sk-or-hk"; forgetClosed();
    for (int i = 0; i < 3; i++) { got.clear(); CHECK(chat(h, k, past, no, [&](const std::string &d) { got += d; }, e) && !got.empty() && e.empty()); }
    CHECK(say(h, k, "Hello", no, sink, e) && e.empty()); CHECK(say(h, k, "你好呀", no, sink, e, true) && e.empty());
    std::vector<int16_t> p(3000, 5); std::string t; CHECK(transcribe(h, k, p.data(), 3000, no, t, e));
    k.chat = "openai/gpt-5.4-mini"; CHECK(!chat(h, k, past, no, [](const std::string &) {}, e)); CHECK(e == "gpt-5.4-mini is not available here. Swipe left to choose another."); puts(e.c_str());
    k.speak = "google/gemini-3.8-flash-lite-tts"; k.voice = "Puck"; CHECK(!say(h, k, "Hello", no, sink, e) && e.find("Swipe left") != std::string::npos);
    CHECK(tryChat(h, k, "openai/gpt-5.4-mini", no) == 403); CHECK(tryChat(h, k, "qwen/qwen4-35b-a3b", no) == 200);
    CHECK(tryVoice(h, k, "hexgrad/kokoro-82m", "af_heart", false, no) == 200); CHECK(tryVoice(h, k, "google/gemini-3.8-flash-lite-tts", "Puck", true, no) == 403);
    forgetClosed();
  }
  { // time
    CHECK(h.date() > TIME_KNOWN && labs((long)h.date() - (long)time(nullptr)) < 5);
    CHECK(httpDate("Tue, 29 Dec 2026 13:17:20 GMT") == 1798550240); CHECK(!httpDate("") && !httpDate("Tue, 29 Dec 2026") && !httpDate("Tuesday, 29-Dec-26 13:17:20 GMT") && !httpDate("Tue, 29 Foo 2026 13:17:20 GMT"));
    for (uint32_t t = TIME_KNOWN; t < 2500000000u; t += 7654321) {
      uint8_t r[8]; toChip(t, r); CHECK(fromChip(r) == t);
      time_t u = t; tm c; gmtime_r(&u, &c); CHECK(c.tm_wday == r[5] && epochOf(c.tm_year + 1900, c.tm_mon + 1, c.tm_mday, c.tm_hour, c.tm_min, c.tm_sec) == t);
      r[1] |= 0x80; CHECK(!fromChip(r)); r[1] &= 0x7F; r[0] = 0; CHECK(!fromChip(r));
    }
    // Every zone on the list means what it says, winter and summer.
    static const struct { const char *name; int winter, summer; } Z[] = {{"Hong Kong", 480, 480}, {"Tokyo", 540, 540}, {"Bangkok", 420, 420}, {"Delhi", 330, 330}, {"Dubai", 240, 240}, {"Paris", 60, 120}, {"London", 0, 60},
      {"New York", -300, -240}, {"Chicago", -360, -300}, {"Denver", -420, -360}, {"Los Angeles", -480, -420}, {"Sydney", 660, 600}, {"Auckland", 780, 720}, {"UTC", 0, 0}};
    size_t seen = 0;
    for (auto &o : Picker::options(Picker::Clock)) for (auto &z : Z) if (!strcmp(o.name, z.name)) {
      seen++; setenv("TZ", o.model ? o.model : Settings().clock.c_str(), 1); tzset(); tm c;
      time_t w = epochOf(2027, 1, 15, 0, 0, 0), u = epochOf(2027, 7, 15, 0, 0, 0);
      localtime_r(&w, &c); CHECK(c.tm_gmtoff == z.winter * 60); localtime_r(&u, &c); CHECK(c.tm_gmtoff == z.summer * 60);
    }
    CHECK(seen == Picker::options(Picker::Clock).size() - 1);
  }
  { // the history: flash that can only clear bits, power cuts, wear
    std::vector<uint8_t> mem(Diary::BYTES, 0x3C); long left = -1; std::vector<int> wear(Diary::SECTORS);
    Diary::Flash f = {[&](size_t a, void *to, size_t n) { memcpy(to, &mem[a], n); return true; },
      [&](size_t a, const void *p, size_t n) { for (size_t i = 0; i < n; i++) { if (left == 0) return false; if (left > 0) left--; CHECK(a + i < mem.size() && mem[a + i] == 0xFF); mem[a + i] &= ((const uint8_t *)p)[i]; } return true; },
      [&](size_t a, size_t n) { if (left == 0) return false; memset(&mem[a], 0xFF, n); for (size_t i = a; i < a + n; i += 4096) wear[i / 4096]++; return true; }};
    { Diary d; CHECK(d.load(f).empty()); }      // whatever was there before
    std::vector<std::string> want; srand(5);
    for (int boot = 0; boot < 60; boot++) {
      Diary d; auto got = d.load(f);
      const size_t n = std::min(want.size(), Diary::KEPT); CHECK(got.size() == n);
      for (size_t i = 0; i < n && i < got.size(); i++) { CHECK(std::string(got[i].text.data(), got[i].text.size()) == want[want.size() - n + i]); CHECK(got[i].orb == (got[i].text.size() % 2 == 1) && got[i].at == 1800000000 + got[i].text.size()); }
      if (boot % 3 == 2) left = rand() % 3000;
      for (int i = 0; i < 40; i++) {
        std::string t; for (int k = rand() % 8 ? rand() % 60 + 1 : 700; k--;) t += "你好 ok"[0] ? (rand() % 2 ? "嘅" : "a") : "";
        Diary::Entry x = {d.nextId(), 0, false, Diary::fit(t)}; x.at = 1800000000 + x.text.size(); x.orb = x.text.size() % 2;
        if (!d.write(f, x)) break;
        want.push_back(std::string(x.text.data(), x.text.size()));
      }
      left = -1;
    }
    int hi = 0, lo = 1 << 30; for (int w : wear) { hi = std::max(hi, w); lo = std::min(lo, w); } printf("  history sectors erased %d to %d times\n", lo, hi); CHECK(hi - lo <= 2);
    { Diary d; d.load(f); CHECK(d.clear(f)); CHECK(d.write(f, {1, 2, true, "x"})); } { Diary d; auto g = d.load(f); CHECK(g.size() == 1 && g[0].text == "x"); }
    const auto cut = Diary::fit(std::string(1496, 'a') + "嘅嘅嘅"); CHECK(cut.size() <= Diary::LONGEST && cut.substr(cut.size() - 4) == "a...");
  }
  { // the pages under a finger
    Picker p; Settings k; uint32_t t = 1000; using P = Picker;
    auto tap = [&](float x, float y) { p.touch(true, x, y, t += 40, k); p.touch(true, x + 3, y - 2, t += 40, k); return p.touch(false, 0, 0, t += 40, k); };
    auto drag = [&](float x0, float y0, float x1, float y1) { p.touch(true, x0, y0, t += 30, k); for (int i = 1; i <= 8; i++) p.touch(true, x0 + (x1 - x0) * i / 8, y0 + (y1 - y0) * i / 8, t += 30, k); const auto e = p.touch(false, 0, 0, t += 30, k); for (int i = 0; i < 100; i++) p.glide(.03f, 2000, k); return e; };
    CHECK(tap(100, 100) == P::Nothing && !p.isOpen());
    p.openMenu(t); CHECK(tap(100, 266) == P::Nothing && p.list() == P::Chat);
    CHECK(tap(100, 160) == P::Nothing && p.page() == P::List);       // only Automatic yet, so nothing below it
    p.mark(P::Chat, 1, true); p.mark(P::Chat, 2, false); p.mark(P::Chat, 4, true); ui::Menu m; p.view(k, "", m); CHECK(m.rows.size() == 3 && m.rows[0].checked);
    CHECK(tap(100, 230) == P::Changed && k.chat == "mistralai/mistral-large-2512" && p.page() == P::Menu);
    p.reset(); p.mark(P::Chat, 4, false); tap(100, 266); p.view(k, "", m); CHECK(m.rows.size() == 2 && m.rows[1].checked && m.rows[1].small == "Not available here");
    CHECK(tap(100, 100) == P::Changed && k.chat == Settings().chat); tap(100, 266); CHECK(tap(100, 100) == P::Nothing && p.page() == P::Menu);
    CHECK(drag(100, 200, 260, 205) == P::Nothing && !p.isOpen());     // sideways: back
    p.openMenu(t); tap(100, 176); CHECK(p.list() == P::LiveVoice); drag(260, 200, 100, 190); CHECK(p.page() == P::Menu); tap(60, 40); CHECK(!p.isOpen());
    auto low = [&] { drag(100, 440, 100, 90); drag(100, 440, 100, 90); }; p.openMenu(t); low(); tap(100, 100); CHECK(p.list() == P::Clock); drag(100, 400, 100, 50); tap(100, 380); CHECK(k.clock != "HKT-8" && k.clock != "hand" && p.page() == P::Menu); printf("  zone %s\n", k.clock.c_str());
    low(); tap(100, 100); CHECK(tap(100, 170) == P::Nothing && p.wantsDial() && !p.wantsDial()); p.openDial(23, 59);
    tap(90, 110); CHECK(p.hour() == 0); tap(90, 290); CHECK(p.hour() == 23); tap(270, 110); CHECK(p.minute() == 0 && p.hour() == 23); tap(270, 290); CHECK(p.minute() == 59);
    for (int i = 0; i < 60; i++) p.touch(true, 270, 110, t += 30, k);
    p.touch(false, 0, 0, t += 30, k); CHECK(p.minute() > 5 && p.minute() < 20);
    CHECK(tap(180, 390) == P::SetTime && k.clock == "hand" && p.page() == P::Menu);
    low(); tap(100, 170); CHECK(p.list() == P::Keep); CHECK(tap(100, 230) == P::Nothing); p.view(k, "", m); CHECK(m.rows[2].small.find("again") != std::string::npos); CHECK(tap(100, 230) == P::Clear && p.page() == P::Story);
    p.openStory(t); p.glide(.03f, 0, k); p.glide(.03f, 2000, k); p.view(k, "", m); CHECK(m.scroll > 1600); drag(100, 100, 100, 300); p.view(k, "", m); CHECK(m.scroll < 1500 && m.scroll > 500); drag(100, 200, 300, 200); CHECK(!p.isOpen());
    // Updates and speed are the last two rows, and an update that waits is the first.
    p.openMenu(t); low(); CHECK(tap(100, 400) == P::Nothing && p.page() == P::Speed); p.facts.speed = {{"a", "b"}}; p.view(k, "", m); CHECK(m.lines.size() == 1); tap(100, 40);
    low(); CHECK(tap(100, 320) == P::Look && p.page() == P::Updates); p.facts.button = ""; CHECK(tap(180, 390) == P::Nothing); p.facts.button = "Check again"; CHECK(tap(180, 390) == P::Look);
    p.facts.ready = p.facts.installs = true; p.facts.button = "Update now"; tap(100, 40); CHECK(p.page() == P::Menu); CHECK(tap(100, 100) == P::Nothing && p.page() == P::Updates); CHECK(tap(180, 200) == P::Nothing); CHECK(tap(180, 390) == P::Install);
    p.facts.busy = true; tap(100, 40); drag(100, 200, 260, 205); CHECK(p.page() == P::Updates); p.facts.busy = false; tap(100, 40);
    CHECK(tap(100, 266) == P::Nothing && p.list() == P::LiveVoice); p.close();
    p.facts.ready = false; p.openMenu(t); p.facts.networks = {{"Automatic", "", true, false}, {"Home", "Saved, strong", false, false}, {"Cafe", "Needs its password, fair", false, true}};
    tap(100, 100); CHECK(p.page() == P::Networks); p.view(k, "", m); CHECK(m.rows.size() == 3 && m.rows[0].checked); CHECK(tap(100, 170) == P::Join && p.network() == "Home" && p.page() == P::Networks); CHECK(tap(100, 100) == P::Join && p.network().empty());
    CHECK(tap(100, 240) == P::Nothing && p.page() == P::Password); CHECK(tap(180, 200) == P::Nothing); CHECK(tap(180, 390) == P::Setup && p.network() == "Cafe"); tap(100, 40); CHECK(p.page() == P::Networks); CHECK(tap(100, 440) == P::Nothing); tap(100, 40); CHECK(p.page() == P::Menu); p.close(); p.facts.ready = false;
    for (int i = 0; i < 200000; i++) { if (rand() % 999 == 0) p.facts.ready = rand() % 2; if (!p.isOpen()) p.openMenu(t); if (rand() % 97 == 0) p.openDial(3, 3); if (rand() % 13 == 0) p.mark(rand() % 4, rand() % 5, rand() % 2); p.touch(rand() % 4, rand() % 368, rand() % 448, t += rand() % 60, k); p.glide(.03f, rand() % 3000, k); p.wantsDial(); p.view(k, "x", m); CHECK(m.scroll >= 0); }
  }
  { // Wi-Fi networks
    std::string mp = "a", ot; addNet("Main", mp, ot, "B", "b"); addNet("Main", mp, ot, "C", "c"); addNet("Main", mp, ot, "B", "b2"); addNet("Main", mp, ot, "Main", "a2"); addNet("Main", mp, ot, "", "x");
    CHECK(mp == "a2" && ot == "C\tc\nB\tb2\n");
    auto n = unpackNets("Cafe\tp3\nHotel\tp2\n"); CHECK(n.size() == 2 && n[1].ssid == "Hotel" && n[1].pass == "p2"); CHECK(packNets(n) == "Cafe\tp3\nHotel\tp2\n"); CHECK(unpackNets("").empty());
    auto o = bestFirst(n, {{"Other", -20}, {"Hotel", -70}}); CHECK(!o.empty() && o[0].ssid == "Hotel");
    preferNet(o, "Cafe"); CHECK(o.size() == 2 && o[0].ssid == "Cafe" && o[1].ssid == "Hotel"); preferNet(o, "none"); preferNet(o, ""); CHECK(o[0].ssid == "Cafe");
    using F = WifiFail; CHECK(wifiProblem({}).empty()); CHECK(wifiProblem({{"A", F::Away}, {"B", wifiFail(15)}}) == "Wrong password for \"B\"."); CHECK(wifiProblem({{"A", F::Away}, {"B", F::Away}}).find("None of your 2") == 0); CHECK(wifiProblem({{"A", wifiFail(201)}}).find("Can't find \"A\"") == 0); CHECK(wifiProblem({{"A", F::NoAddress}, {"B", wifiFail(5)}}).find("\"A\" let") == 0);
  }
}
// Every look, while everything changes at random: drawing only what moved must give the whole picture.
static void looks() {
  using namespace ui;
  static uint32_t lut[Screen::BOX * Screen::BOX]; static uint16_t shown[W * H], part[W * Screen::ROWS], full[W * Screen::ROWS];
  Screen sc; sc.begin(lut); View v; srand(5); long sent = 0, wrong = 0, by[5] = {}, frames[5] = {};
  v.caption = "Tap to chat"; v.time = "21:17"; v.battery = 50;
  for (int i = 0; i < 6000; i++) {
    if (rand() % 60 == 0) v.face = (Face)(rand() % 5);
    if (rand() % 25 == 0) v.mode = (Mode)(rand() % 7);
    if (rand() % 70 == 0) { v.cost = "$0.0" + std::to_string(rand() % 99); v.context = std::to_string(rand() % 999) + " ctx"; }
    if (rand() % 90 == 0) { v.charging = v.ring = rand() % 2; }
    if (rand() % 80 == 0) v.menu.page = rand() % 3 ? Menu::None : Menu::List;
    v.level = v.mode == Mode::Listening || v.mode == Mode::Speaking ? rand() % 100 / 99.f : 0;
    sc.frame(v, .02f);
    for (int s = 0; s < H / Screen::ROWS; s++) {
      int x0, x1; const int y0 = s * Screen::ROWS;
      if (sc.damage(s, x0, x1)) {
        CHECK(x0 >= 0 && x1 <= W && !(x0 & 1) && !(x1 & 1)); sc.strip(y0, Screen::ROWS, part, x0, x1); sent += x1 - x0; by[(int)v.face] += x1 - x0;
        for (int y = 0; y < Screen::ROWS; y++) memcpy(shown + (y0 + y) * W + x0, part + y * (x1 - x0), (x1 - x0) * 2);
      }
      sc.strip(y0, Screen::ROWS, full); wrong += memcmp(full, shown + y0 * W, sizeof full) != 0;
    }
    frames[(int)v.face]++;
  }
  CHECK(!wrong); for (int f = 0; f < 5; f++) printf("  look %d sends %.0f%% of the screen a frame\n", f, by[f] * 100. * Screen::ROWS / frames[f] / (W * H));
  Settings k; Picker p; p.openMenu(1); Menu m; uint32_t t = 1; bool seen = false;
  auto drag = [&](int y0, int y1) { p.touch(true, 100, y0, t += 50, k); p.touch(true, 100, y1, t += 300, k); p.touch(false, 0, 0, t += 300, k); };
  for (int y = 100; y < 440; y += 38) { p.openMenu(t); drag(440, 90); drag(440, 90); drag(y, y); if (p.list() == Picker::Style) { seen = true; drag(240, 240); CHECK(k.look == "pet" && !p.isOpen()); break; } }
  CHECK(seen);
}
static void costs() {
  Usage u; Usage::Owed o; CHECK(u.cost() == "$0.000" && u.context() == "0 ctx" && !u.waiting() && !u.due(5, o));
  u.add(1, .0003, 640); CHECK(u.cost() == "<$0.001" && u.context() == "640 ctx"); u.add(1, .0117, 0); CHECK(u.cost() == "$0.012" && u.context() == "640 ctx");
  u.add(1, .0874, 1240); CHECK(u.cost() == "$0.099" && u.context() == "1.2K ctx"); u.add(1, .0004, 9960); CHECK(u.cost() == "$0.10" && u.context() == "10K ctx"); u.add(1, 1.4, 1048576); CHECK(u.cost() == "$1.50" && u.context() == "1.0M ctx");
  u.add(1, 98.4, 999400); CHECK(u.cost() == "$100" && u.context() == "999K ctx");
  const uint32_t t = 0xFFFFFC00u;               // across the wrap of millis()
  u.startOver(); u.owe(2, "a", t); u.owe(2, "b", t); u.owe(1, "old", t); CHECK(u.cost() == "$0.000" && u.context() == "0 ctx" && !u.due(t + 1000, o)); CHECK(u.due(t + 1500, o) && o.id == "a");
  u.later(o, t + 1500); CHECK(u.due(t + 1500, o) && o.id == "b"); u.paid(o, .02); u.paid(o, .02); CHECK(u.cost() == "$0.020" && !u.due(t + 4000, o) && u.due(t + 4500, o) && o.id == "a");
  Usage old = u; old.startOver(); old.paid(o, 1); old.later(o, 0); old.add(2, 1, 5); CHECK(old.cost() == "$0.000" && old.context() == "0 ctx" && !old.waiting());
  int n = 1; for (uint32_t ms = t + 4500; u.waiting() && n < 99; ms += 500) if (u.due(ms, o)) { u.later(o, ms); n++; }
  CHECK(n == 6 && u.cost() == "$0.020+"); for (int i = 0; i < 50; i++) u.owe(2, std::to_string(i), 0); CHECK(u.due(9999, o) && o.id == "10");
  // The same over requests: what is told at once, and what has to be asked for.
  Tcp t2; Http h(t2); Settings s; s.key = "sk-or-test"; Cancel no = [] { return false; }; std::string e, x; std::vector<Bill> b; const Till till = [&](const Bill &q) { b.push_back(q); };
  std::vector<int16_t> p(3000, 5); CHECK(transcribe(h, s, p.data(), 3000, no, x, e, till) && b.size() == 1 && fabs(b[0].dollars - .00002) < 1e-9 && b[0].later.empty() && !b[0].context);
  History past; past.add("user", "hi"); CHECK(chat(h, s, past, no, [](const std::string &) {}, e, till) && b.size() == 2 && fabs(b[1].dollars - .0004) < 1e-9 && b[1].context == 1240 && b[1].later.empty());
  double d = -1; CHECK(say(h, s, "hello", no, [](const int16_t *, size_t) { return true; }, e, false, till) && b.size() == 3 && !b[2].dollars && b[2].later.find("gen-") == 0);
  CHECK(costOf(h, s, b[2].later, no, d) == 404 && d == -1); usleep(500000); CHECK(costOf(h, s, b[2].later, no, d) == 200 && fabs(d - .0008) < 1e-9);
  CHECK(costOf(h, s, "a b\r\nX: y", no, d) == 400);
  CHECK(!say(h, s, "hello", no, [](const int16_t *, size_t) { return false; }, e, false, till) && b.size() == 4 && !b[3].later.empty());        // cut off
  History m; m.add("user", "slow"); int words = 0; CHECK(!chat(h, s, m, [&] { return words >= 3; }, [&](const std::string &) { words++; }, e, till) && b.size() == 5 && b[4].later.find("gen-") == 0 && !b[4].context);
  Settings w = s; w.key = "wrong"; CHECK(!say(h, w, "x", no, [](const int16_t *, size_t) { return true; }, e, false, till) && !chat(h, w, past, no, [](const std::string &) {}, e, till) && b.size() == 5);     // refused: free
}
static void updates() {
  const std::string good = "voice-orb-update 1\nbuild 3\npath /a/b/c.bin\nsize 3000000\nsha256 " + std::string(62, '0') + "af\nabout New things: 你好\n", sig = "sig QUJD\n";
  Release r; CHECK(r.read(good + sig) && r.build == 3 && r.size == 3000000 && r.sha[31] == 0xAF && r.path == "/a/b/c.bin" && r.about == "New things: 你好" && r.signedBytes == good.size() && r.sig == "QUJD");
  r.path = "/o/r/v0.4.0.rc-1/voice-orb/x.bin"; CHECK(r.name() == "v0.4.0.rc-1");
  r.path = "/o/r/voice-orb-3/voice-orb/x.bin"; CHECK(r.name() == "Version 3");
  r.path = "/v1"; CHECK(r.name() == "Version 3");
  CHECK(r.read(good + sig));
  CHECK(!r.read(good)); CHECK(!r.read("")); CHECK(!r.read(good + sig + "build 9\n")); CHECK(!r.read(good + "build 9\n" + sig)); CHECK(!r.read("x" + good + sig)); CHECK(!r.read(good + "extra 1\n" + sig));
  for (size_t i = 0; i < good.size(); i++) CHECK(!r.read(good.substr(0, i)));
  srand(2); for (int i = 0; i < 100000; i++) { std::string b = good + sig; for (int k = rand() % 4 + 1; k--;) b[rand() % b.size()] = rand(); r.read(b); }
  Tcp t; Http h(t); Cancel no = [] { return false; }; char b[4096];       // GitHub must never see the key, and a cut download goes on where it stopped
  CHECK(h.request("GET", "/echo", "", 0, nullptr, no, 3000) == 200); std::string e = h.readAll(4000); CHECK(e.find("authorization") == std::string::npos && e.find("range") == std::string::npos);
  h.from(500); CHECK(h.request("GET", "/echo", "", 0, nullptr, no, 3000) == 200); CHECK(h.readAll(4000).find("bytes=500-") != std::string::npos);
  CHECK(h.request("GET", "/echo", "", 0, nullptr, no, 3000) == 200); CHECK(h.readAll(4000).find("bytes=") == std::string::npos); (void)b;
  perf::Recent q; CHECK(q.middle() == 0); for (float v : {900.f, 100.f, 200.f}) q.add(v); CHECK(q.middle() == 200 && q.count() == 3); for (int i = 0; i < 20; i++) q.add(i); CHECK(q.middle() == 15 && q.count() == 9);
  perf::asked(100, true); perf::sounded(1000); perf::sounded(5000); CHECK(perf::liveReply.count() == 1 && perf::liveReply.middle() == 899); perf::asked(100, false); perf::sounded(60000); CHECK(perf::holdReply.count() == 0);
  perf::Drain d; uint32_t ms = 0; d.sample(false, 90, false, 0); for (int i = 0; i <= 1200; i++) d.sample(true, 90 - i / 120, false, ms += 3000);      // 10% in an hour awake
  CHECK(fabs(d.perHour(false) - 10) < .2 && d.perHour(true) < 0); for (int i = 0; i <= 12000; i++) d.sample(true, 80 - i / 2400, true, ms += 3000); CHECK(fabs(d.perHour(true) - .5) < .02);
}
int main() {
  updates();
  costs();
  looks();
  Tcp t; Http h(t); Settings s; s.key = "sk-or-test"; std::string e, text;
  Cancel no = [] { return false; };
  CHECK(checkKey(h, s, e));
  // Every WAV length modulo 3 must survive base64, bit for bit.
  for (int n : {5000, 5001, 5002, 746, 747, 480000}) {
    std::vector<int16_t> p(n); long sum = 0;
    for (int i = 0; i < n; i++) { p[i] = (int16_t)(i * 7919u); sum = (sum + p[i] + 65536) % 65521; }
    CHECK(transcribe(h, s, p.data(), n, no, text, e));
    CHECK(text == "samples " + std::to_string(n) + " sum " + std::to_string(sum));
  }
  History past; past.add("user", "quote \" slash \\ tab \t é");
  std::string got; std::vector<std::string> said; Chunker ch; std::string x;
  CHECK(chat(h, s, past, no, [&](const std::string &d) { got += d; ch.add(d); while (ch.next(x, false)) said.push_back(x); }, e));
  while (ch.next(x, true)) said.push_back(x);
  CHECK(got.find("quote \" slash \\ tab \t é") != std::string::npos && got.find("日本語 too.\nBye.") != std::string::npos);
  for (auto &q : said) printf("  spoken: %s\n", q.c_str());
  CHECK(said.back() == "Bye.");
  size_t n = 0; int peak = 0;
  auto sink = [&](const int16_t *p, size_t k) { n += k; for (size_t i = 0; i < k; i++) if (abs(p[i]) > peak) peak = abs(p[i]); return true; };
  CHECK(say(h, s, "hello", no, sink, e)); CHECK(n == 24000 && peak <= 9000 && peak > 8900);
  { // Chinese goes to its own voice, a missing model has a stand-in, and WAV replies work
    auto lastCall = [&] { std::string all; char b[4096]; FILE *f = popen("curl -s --noproxy localhost localhost:8099/log", "r"); while (size_t k = fread(b, 1, sizeof b, f)) all.append(b, k); pclose(f); return all.substr(all.rfind("{\"url\"")); };
    Settings z = s; z.speak = "hexgrad/kokoro-82m"; z.voice = "af_heart";
    n = 0; CHECK(say(h, z, "Hello there.", no, sink, e) && n == 24000); CHECK(lastCall().find("af_heart") != std::string::npos);
    n = 0; CHECK(say(h, z, "你好呀，食咗飯未？", no, sink, e, true) && n == 24000);
    std::string l = lastCall(); CHECK(l.find("gemini-3.8-flash-lite-tts") != std::string::npos && l.find("Kore") != std::string::npos && l.find("Hong Kong Cantonese") != std::string::npos);
    CHECK(say(h, z, "你好，吃饭了吗？", no, sink, e)); CHECK(lastCall().find("instructions") == std::string::npos);
    z.zhSpeak = "gone/x"; n = 0; CHECK(!say(h, z, "你好。", no, sink, e, true) && n == 0 && e == "x is not available here. Swipe left to choose another."); e.clear();
    z.speak = "gone/x"; CHECK(!say(h, z, "Hi", no, sink, e) && !e.empty()); e.clear();
    z.speak = "wav/x"; n = 0; peak = 0; CHECK(say(h, z, "Hi", no, sink, e) && n == 24000 && peak <= 9000);
    t.tiny = true; n = 0; CHECK(say(h, z, "Hi", no, sink, e) && n == 24000); t.tiny = false;
    std::vector<int16_t> p(3000, 5); z.hear = "gone/asr"; CHECK(transcribe(h, z, p.data(), 3000, no, text, e) && text == "samples 3000 sum 60000" && e.empty());
    z.key = "wrong"; CHECK(!transcribe(h, z, p.data(), 3000, no, text, e) && !e.empty()); e.clear();
    CHECK(isCantonese("我哋系边度")); CHECK(isCantonese("你食咗飯未")); CHECK(isCantonese("梗係可以")); CHECK(!isCantonese("我们去哪里吃饭？这没关系，咱们走吧。")); CHECK(!isCantonese("這是什麼關係？")); CHECK(!isCantonese("Hello"));
    CHECK(hasHan("OK 好") && hasHan("ひ") && hasHan("𨋢") && !hasHan("Hello, “café”…") && !hasHan("한국어"));
  }
  t.tiny = true;                                                    // replies cut at every possible place
  for (int i = 0; i < 6; i++) {
    std::string g2; n = 0;
    CHECK(chat(h, s, past, no, [&](const std::string &d) { g2 += d; }, e) && g2 == got);
    CHECK(say(h, s, "hello", no, sink, e) && n == 24000);
  }
  t.tiny = false;
  Settings r = s; r.speak = "rate/16k"; n = 0;
  CHECK(say(h, r, "hello", no, sink, e)); CHECK(n > 23990 && n < 24010 && peak <= 9000);
  CHECK(t.connects == 1);                                          // one connection for all of it
  CHECK(say(h, s, "then drop", no, sink, e)); usleep(100000);      // server hangs up while idle
  CHECK(checkKey(h, s, e)); CHECK(t.connects == 2);
  CHECK(say(h, s, "then drop", no, sink, e)); usleep(100000);
  CHECK(h.warmUp()); CHECK(t.connects == 3); CHECK(h.warmUp() && checkKey(h, s, e)); CHECK(t.connects == 3);
  r.speak = "mp3/x"; CHECK(!say(h, r, "x", no, sink, e)); puts(e.c_str());
  r = s; r.chat = "none/none"; CHECK(!chat(h, r, past, no, [](const std::string &) {}, e)); puts(e.c_str());
  CHECK(e.find("not available here") != std::string::npos);
  more(t, h);
  r = s; r.key = "wrong"; CHECK(!checkKey(h, r, e)); puts(e.c_str());
  e.clear(); History m; m.add("user", "midfail"); CHECK(!chat(h, s, m, no, [](const std::string &) {}, e)); puts(e.c_str());
  // Cancelling stops at once, says nothing, and the next request still works.
  m.clear(); m.add("user", "slow"); int words = 0; e = "x"; const uint32_t t0 = t.ms();
  CHECK(!chat(h, s, m, [&] { return words >= 3; }, [&](const std::string &) { words++; }, e));
  CHECK(e.empty() && t.ms() - t0 < 1000);
  CHECK(checkKey(h, s, e));
  CHECK(!say(h, s, "hello", no, [](const int16_t *, size_t) { return false; }, e)); CHECK(checkKey(h, s, e));

  { // Battery: reads the state and never touches how the chip charges
    Pmic p; uint8_t before[256]; for (int i = 0; i < 256; i++) p.r[i] = before[i] = (uint8_t)(i * 37);
    auto g = [&](uint8_t r, uint8_t &v) { v = p.r[r]; return true; };
    auto w = [&](uint8_t r, uint8_t v) { p.r[r] = v; p.writes++; return true; };
    Charger<decltype(g), decltype(w)> c(g, w);
    CHECK(c.begin());
    for (int i = 0; i < 256; i++) if (i != 0x68 && i != 0x18 && i != 0x30) CHECK(p.r[i] == before[i]);
    CHECK((p.r[0x18] & 0xF7) == (before[0x18] & 0xF7) && (p.r[0x68] & 0xFE) == (before[0x68] & 0xFE) && (p.r[0x30] & 0xFE) == (before[0x30] & 0xFE));
    const int w0 = p.writes;
    p.r[0x00] = 0x28; p.r[0x01] = 0x22; p.r[0xA4] = 40; p.r[0x34] = 0x0E; p.r[0x35] = 0x74;
    Charge q = c.read(); CHECK(q.usb && q.battery && q.state == Charge::Charging && q.percent == 40 && q.millivolts == 3700);
    p.r[0x01] = 0x05; CHECK(c.read().state == Charge::Charging); c.read(); CHECK(c.read().state == Charge::Paused);
    p.r[0x01] = 0x04; CHECK(c.read().state == Charge::Full);
    p.r[0x00] = 0x08; q = c.read(); CHECK(!q.usb && q.state == Charge::Off); CHECK(p.writes == w0);
    TimeToFull t; q.state = Charge::Charging; int m = 0; uint32_t ms = 1;
    for (q.percent = 40; q.percent < 45; q.percent++, ms += 60000) { m = t.minutes(q, ms); if (q.percent < 43) CHECK(m == -1); }
    printf("  minutes to full from 44%% at 1%% a minute: %d\n", m); CHECK(m > 55 && m < 80);
    q.state = Charge::Off; CHECK(t.minutes(q, ms) == -1);
  }
  { // Noticing speech: loud, quiet, in a noisy room, a click, and a pause inside a sentence
    srand(2); int d = 0;
    { Vad v; spoken(v, 0, 1000, 20, d); CHECK(d == 0); const uint32_t at = spoken(v, 1500, 1500, 20, d); CHECK(at && at <= 120); spoken(v, 0, 400, 20, d); CHECK(d == 0);
      spoken(v, 1500, 800, 20, d); spoken(v, 0, 700, 20, d); CHECK(d == 1); spoken(v, 0, 20000, 20, d); CHECK(d == 1); }
    { Vad v; d = 0; spoken(v, 0, 1000, 20, d); spoken(v, 130, 1000, 20, d); spoken(v, 0, 700, 20, d); CHECK(d == 1); }
    { Vad v; d = 0; spoken(v, 0, 3000, 400, d); CHECK(d == 0); spoken(v, 3000, 1000, 400, d); spoken(v, 0, 700, 400, d); CHECK(d == 1); }
    { Vad v; d = 0; spoken(v, 0, 1000, 20, d); spoken(v, 4000, 100, 20, d); spoken(v, 0, 2000, 20, d); CHECK(d == 0); }
    { Vad v; d = 0; spoken(v, 1500, 1000, 20, d); spoken(v, 0, 700, 20, d); CHECK(d == 1); }     // talking from the very start
    { Vad v; d = 0; spoken(v, 0, 1000, 20, d); spoken(v, 0, 60000, 500, d); d = 0; spoken(v, 0, 5000, 500, d); CHECK(d == 0); spoken(v, 4000, 1000, 500, d); spoken(v, 0, 700, 500, d); CHECK(d == 1); }  // a fan starts
    { Vad v; d = 0; spoken(v, 0, 3000, 20, d); spoken(v, 2000, 1000, 20, d); spoken(v, 2000, 500, 900, d); CHECK(d == 0); spoken(v, 0, 1200, 900, d); CHECK(d == 1); spoken(v, 0, 9000, 900, d); CHECK(d == 1 && v.state() == Vad::Waiting); }   // noise starts while somebody talks
    { // On the way to a live conversation the room is silent, and the first word is whole
      std::vector<int16_t> ring(24000 * 2), all; Flow f; f.begin(ring.data(), ring.size()); f.clear(); int16_t in[240], out[960]; int now = 0;
      auto feed = [&](int blocks, bool talking) { for (int k = 0; k < blocks; k++) { for (auto &x : in) x = (int16_t)(1 + now++ % 30000); f.write(in, 240, talking); size_t n; while ((n = f.read(out, 960))) all.insert(all.end(), out, out + n); } };
      feed(300, false); CHECK(all.size() == 72000 && *std::max_element(all.begin(), all.end()) == 0);
      all.clear(); const int from = now; feed(100, true); CHECK(all.size() == 24000 + 14400 && all[0] == 1 + (from - 14400) % 30000);
      bool whole = true; for (size_t i = 1; i < all.size(); i++) whole &= all[i] == all[i - 1] + 1 || all[i] == 1; CHECK(whole);
      all.clear(); feed(100, false); CHECK(all.size() == 24000 && *std::max_element(all.begin(), all.end()) == 0);
    }
    Lift l; int16_t b[240]; int pk = 0; for (int k = 0; k < 600; k++) { for (int i = 0; i < 240; i++) b[i] = (int16_t)(700 * sinf(i * .2f)); l.run(b, 240, true, 500); pk = 0; for (auto x : b) pk = std::max(pk, abs(x)); }
    printf("  lifted 700 to %d\n", pk); CHECK(pk > 4000 && pk < 6000);
  }
  { // The live connection
    for (size_t n : {0, 1, 2, 3, 4, 5, 300}) { std::string r(n, 0); for (auto &c : r) c = (char)rand(); char o[500]; const size_t k = base64((const uint8_t *)r.data(), n, o); CHECK(unbase64(std::string(o, k), 0, k) == r); }
    Tcp lt; Http lh(lt); Live v(lt); Settings q = s; History past2; past2.add("user", "I am \"Jo\""); past2.add("assistant", "Hi");
    std::vector<int16_t> loud(960), none(960); for (int i = 0; i < 960; i++) loud[i] = (int16_t)(6000 * sinf(i * .1f));
    auto talk = [&](int cancelAfter) {
      std::string words, seen; size_t bytes = 0; LiveEvent ev; int r = 0; bool done = false; int sounds = 0; const uint32_t t0 = lt.ms(); uint32_t next = t0; int k = 0;
      while (!done && lt.ms() - t0 < 9000) {
        if (lt.ms() >= next && k < 60) { if (!v.sound(k < 15 ? loud.data() : none.data(), 960)) break; next += 40; k++; }
        if ((r = v.poll(ev)) < 0) break;
        if (!r) { usleep(2000); continue; }
        if (ev.kind == LiveEvent::Words) words += ev.text;
        else if (ev.kind == LiveEvent::Sound) { bytes += ev.text.size(); if (++sounds == cancelAfter) CHECK(v.stopAnswer(123, true)); }
        else if (ev.kind != LiveEvent::Other) seen += "?SEHBxxDF"[ev.kind];
        done = ev.kind == LiveEvent::Done;
      }
      printf("  live: %s, %zu samples, \"%.40s\"\n", seen.c_str(), bytes / 2, words.c_str());
      return std::make_pair(seen, bytes / 2);
    };
    CHECK(checkKey(lh, q, e)); const int before = lt.connects;
    CHECK(v.open(q, past2, lh.handOver(), false, no) == 101 && lt.connects == before);
    auto r1 = talk(0); CHECK(r1.first == "SEBD" && r1.second == 144000 && v.answered && v.dollars > .019f && v.context == 1500);
    auto r2 = talk(5); CHECK(r2.first == "SEBD" && r2.second < 60000); v.close();
    q.live = "elevenlabs/x"; CHECK(v.open(q, past2, false, false, no) == 101); CHECK(talk(0).first == "SEHBD"); v.close();
    q.live = "gone/live"; int st = v.open(q, past2, false, false, no); CHECK(st == 403); puts(v.whyRefused(st).c_str());
    q.live = "poor/live"; st = v.open(q, past2, false, false, no); CHECK(st == 402); puts(v.whyRefused(st).c_str());
    q.live = "picky/live"; CHECK(v.open(q, past2, false, false, no) == 101); CHECK(talk(0).first == "" && !v.answered); puts(v.whyClosed().c_str());
    CHECK(v.open(q, past2, false, true, no) == 101); CHECK(talk(0).first == "SEBD"); v.close();
    CHECK(checkKey(lh, s, e));
  }
  // History stays bounded and starts with a question.
  for (int i = 0; i < 60; i++) { past.add("user", std::string(300, 'q')); past.add("assistant", std::string(600, 'a')); }
  CHECK(past.size() <= 20 && past.turns()[0].first == "user");

  // Cutting text gives the same pieces however it arrives, and loses nothing.
  const std::string story = "Hi there! Dr. Smith paid 3.50 for tea. " + std::string("It was, by most accounts, a rather long and winding sentence that simply refused to stop, going on past every reasonable limit, until finally it did. ") + "短い文です。これは二つ目の文です。Ok.";
  CHECK(cutAll(story, 1) == cutAll(story, 7) && cutAll(story, 1) == cutAll(story, 9999));
  for (auto &q : cutAll(story, 3)) { printf("  piece: %s\n", q.c_str()); CHECK(q.size() < 460); }

  const std::string canto = "梗係可以啦！你想去邊度食嘢呀？佢話：「我哋聽日先去啦。」跟住就走咗，冇再返嚟，因為嗰日落雨落得好大，全部人都匿喺屋企唔肯出街，連樓下間茶餐廳都冇開門，搞到我哋淨係食咗個杯麵就算，真係好肚餓呀。";
  CHECK(cutAll(canto, 1) == cutAll(canto, 9999) && cutAll(canto, 1) == cutAll(canto, 5));
  std::string joined;
  for (auto &q : cutAll(canto, 2)) { printf("  piece: %s\n", q.c_str()); CHECK(q.size() <= 156); CHECK(q.compare(0, 3, "」") != 0); joined += q; }
  CHECK(joined == canto);

  // Down-sampling keeps speech tones and removes what would fold back.
  auto tone = [&](float hz) {
    Down24to16 d; std::vector<int16_t> in(24000), out(16100);
    for (int i = 0; i < 24000; i++) in[i] = (int16_t)(10000 * sinf(6.2831853f * hz * i / 24000));
    size_t w = 0; for (int i = 0; i < 24000; i += 240) w += d.run(&in[i], 240, &out[w]);
    CHECK(w == 16000); double q = 0; for (size_t i = 500; i < w; i++) q += out[i] * (double)out[i];
    return sqrt(q / (w - 500)) / 7071;
  };
  printf("  gain 300 Hz %.3f, 3 kHz %.3f, 6 kHz %.3f, 9 kHz %.4f, 11 kHz %.4f\n", tone(300), tone(3000), tone(6000), tone(9000), tone(11000));
  CHECK(fabs(tone(3000) - 1) < .02 && tone(9000) < .02);
  // Quiet room is ignored, quiet speech with an offset is found, trimmed and raised.
  std::vector<int16_t> q(48000); srand(1);
  for (auto &v : q) v = 200 + rand() % 41 - 20;
  size_t a = 0, k = q.size(); CHECK(!prepare(q.data(), a, k));
  for (int i = 16000; i < 32000; i++) q[i] += (int16_t)(900 * sinf(i * .1f) * fabsf(sinf(i * .0008f)));
  a = 0; k = q.size(); CHECK(prepare(q.data(), a, k)); printf("  trimmed to %zu from %zu\n", k, a);
  CHECK(a > 11000 && a < 16000 && a + k > 31000 && a + k < 37000);
  int pk = 0; for (size_t i = a; i < a + k; i++) pk = std::max(pk, abs(q[i])); CHECK(pk > 5000);
  puts(bad ? "FAILED" : "all passed"); return bad;
}
