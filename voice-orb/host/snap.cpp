#include <functional>
// Renders the screens to PPM files, to check the look without a board.
#include <stdio.h>
#include <string.h>
#include "picker.h"
#include "ui.h"
using namespace ui;
int main(int, char **v) {
  static uint32_t lut[Screen::BOX * Screen::BOX];
  static uint16_t px[W * H];
  const char *said[][2] = {{"What time does the Peak Tram stop running?", "The last tram leaves at eleven at night. Go a little before sunset and you get both views."},
    {"聽日會唔會落雨呀？", "聽日有機會落雨，大約六成，出門記得帶遮呀。"}, {"明天我们去哪里吃早餐？", "可以去附近的茶餐厅，点一份菠萝油和丝袜奶茶。"}, {"Thanks!", "You're welcome. Have a good trip!"}};
  static std::vector<Menu::Talk> talk;
  for (auto &p : said) for (int i = 0; i < 2; i++) talk.push_back({p[i], strlen(p[i]), i ? "Orb, 21:17" : "You, 21:17", !i});
  struct S { const char *name; Mode m; float level; const char *cap, *note; int vol, bat; } all[] = {
    {"idle", Mode::Idle, 0, "Tap to chat, or hold to talk", "Swipe left: settings\nSwipe right: history", -1, 71},
    {"charging", Mode::Idle, 0, "Tap to chat, or hold to talk", "Charging, about 1 h 10 min to full", -1, 64},
    {"full", Mode::Idle, 0, "Tap to chat, or hold to talk", "Fully charged", -1, 100},
    {"free", Mode::Waiting, .1f, "Go ahead, I'm listening", "Tap to end", -1, 58},
    {"refused", Mode::Waiting, .1f, "Live voice failed (403): Realtime is not enabled for this key.", "Tap to end", -1, 58},
    {"listen", Mode::Listening, .8f, "Listening", "Tap to end", -1, 57},
    {"low", Mode::Idle, 0, "Battery low, 15%. Time to charge.", "", -1, 15},
    {"think", Mode::Thinking, 0, "Why is the sky blue at noon but red at sunset?", "", -1, -1},
    {"speak", Mode::Speaking, .6f, "Sunlight scatters in the air, and blue scatters most, so at noon blue reaches you from every direction, even déjà vu “quotes” café.", "Tap to stop the answer", -1, 9},
    {"canto", Mode::Speaking, .6f, "梗係可以啦！你想去邊度食嘢呀？我諗住去旺角食雲吞麵，之後再飲杯凍檸茶，你話好唔好？", "", -1, 82},
    {"canto1", Mode::Speaking, .3f, "佢話：「我哋聽日先去啦。」", "", -1, 100},
    {"mandarin", Mode::Speaking, .6f, "当然可以！我们明天下午三点在 Starbucks 见面，好吗？", "", -1, 64},
    {"mixed", Mode::Thinking, 0, "你部 iPhone 15 Pro 有冇電㗎？𨋢壞咗，行樓梯啦，㩒掣都冇用，嗰度 café 開到 11:30。", "", -1, -1},
    {"volume", Mode::Speaking, .1f, "That is louder.", "", 100, 100},
    {"trouble", Mode::Trouble, 0, "OpenRouter did not accept the key. Hold BOOT to change it.", "", -1, -1},
    {"net1", Mode::Trouble, 0, "Wrong password for \"Home net\".", "Tap to choose a network", -1, 71},
    {"net2", Mode::Trouble, 0, "None of your 3 Wi-Fi networks is in reach.", "Tap to choose a network", -1, 71},
    {"net3", Mode::Trouble, 0, "Joined \"Hotel Lobby\", but it has no internet. It may want you to log in.", "Swipe left to choose another", -1, 71},
    {"setup", Mode::Setup, 0, "Scan with your phone camera", "Wi-Fi: VoiceOrb-4F2A\nPassword: 48213377", -1, -1}};
  auto save = [&](Screen &sc, const char *name) {
    for (int y = 0; y < H; y += 16) sc.strip(y, 16, px + y * W);
    FILE *f = fopen((std::string(v[1]) + "/" + name + ".ppm").c_str(), "wb");
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (uint16_t p : px) { p = p << 8 | p >> 8; uint8_t c[3] = {uint8_t((p >> 11) * 255 / 31), uint8_t((p >> 5 & 63) * 255 / 63), uint8_t((p & 31) * 255 / 31)}; fwrite(c, 3, 1, f); }
    fclose(f);
  };
  auto page = [&](const char *name, std::function<void(Picker &, Settings &)> go, const char *foot = "") {
    Screen sc; sc.begin(lut);
    Picker p; Settings set; View w;
    for (int k = 0; k < Picker::MODELS; k++) for (size_t i = 1; i < Picker::options(k).size(); i++) if (!Picker::options(k)[i].sure) p.mark(k, i, i != 3);
    go(p, set);
    for (int i = 0; i < 3; i++) {
      p.glide(.03f, sc.storyHeight(), set);
      p.view(set, foot, w.menu);
      if (p.page() == Picker::Story) { w.menu.story = &talk; w.menu.version = 1; }
      sc.frame(w, .033f);
    }
    save(sc, name);
  };
  auto tap = [](Picker &p, Settings &s, int y, int x = 150) { static uint32_t t = 1; p.touch(true, x, y, t += 50, s); p.touch(false, 0, 0, t += 50, s); };
  page("p1", [&](Picker &p, Settings &) { p.openMenu(1); });
  page("p2", [&](Picker &p, Settings &s) { s.chat = "mistralai/mistral-large-2512"; p.openMenu(1); tap(p, s, 258); }, "Checking what works here...");
  page("p3", [&](Picker &p, Settings &s) { s.chat = "deepseek/deepseek-v4.1-flash-1214"; p.openMenu(1); tap(p, s, 258); });
  page("p4", [&](Picker &p, Settings &s) { p.openMenu(1); p.touch(true, 100, 400, 1, s); p.touch(true, 100, 100, 300, s); p.touch(false, 0, 0, 600, s); tap(p, s, 200); });
  page("p5", [&](Picker &p, Settings &) { p.openDial(21, 17); });
  page("p6", [&](Picker &p, Settings &s) { p.openMenu(1); p.touch(true, 100, 400, 1, s); p.touch(true, 100, 100, 300, s); p.touch(false, 0, 0, 600, s); tap(p, s, 260); tap(p, s, 240); });
  page("p7", [&](Picker &p, Settings &) { p.openStory(1); });
  auto open = [&](Picker &p, Settings &s, bool speed) { p.openMenu(1); p.touch(true, 100, 400, 1, s); p.touch(true, 100, 100, 300, s); p.touch(false, 0, 0, 600, s); p.touch(true, 100, 440, 1000, s); p.touch(true, 100, 90, 1300, s); p.touch(false, 0, 0, 1600, s); tap(p, s, speed ? 400 : 320); };
  page("u1", [&](Picker &p, Settings &) { p.facts.ready = true; p.facts.now = "v0.5.0 is ready"; p.openMenu(1); });
  page("u2", [&](Picker &p, Settings &s) { p.facts.big = "v0.5.0 is ready"; p.facts.small = "Faster answers and a smoother orb\nTakes about a minute. Your settings and history stay."; p.facts.button = "Update now"; open(p, s, false); });
  page("u3", [&](Picker &p, Settings &s) { p.facts.big = "Getting v0.5.0, 42%"; p.facts.small = "If this stops halfway, your version just stays as it is."; p.facts.progress = .42f; open(p, s, false); });
  page("u4", [&](Picker &p, Settings &s) { p.facts.speed = {{"Moving, calm", "49 / 33 fps"}, {"Drawing a frame", "13.2 ms"}, {"Hands-free answer", "1.12 s (5)"}, {"Hold to talk answer", "2.31 s (3)"}, {"- hearing", "0.92 s (3)"}, {"- thinking", "0.61 s (3)"}, {"- voice", "0.55 s (6)"}, {"Live line opens", "1.31 s"}, {"Secure connection", "0.62 s"}, {"Wi-Fi after sleep", "0.94 s (2)"}, {"Wi-Fi signal", "-58 dBm"}, {"Battery, awake", "14.2% an hour"}, {"Battery, asleep", "32 min so far"}, {"Version", "v0.5.0.rc-1, 96 KB free"}}; open(p, s, true); });
  auto nets = [](Picker &p) { p.facts.wifiFoot = "Only 2.4 GHz networks show up"; p.facts.networks = {{"Automatic", "The strongest one it knows", true, false}, {"Home net", "Connected, strong", false, false}, {"茶餐廳 Free WiFi", "Wrong password. Tap to fix", false, true}, {"Hotel Lobby", "Needs its password, weak", false, true}, {"Office", "Saved, not in reach", false, false}}; };
  page("w1", [&](Picker &p, Settings &) { nets(p); p.facts.wifi = "Home net"; p.facts.now = "v0.5.0, the newest"; p.openMenu(1); });
  page("w2", [&](Picker &p, Settings &) { nets(p); p.openNetworks(1); });
  page("w3", [&](Picker &p, Settings &s) { nets(p); p.openNetworks(1); tap(p, s, 240); });
  { talk.clear(); page("p8", [&](Picker &p, Settings &) { p.openStory(1); }); }
  page("l1", [&](Picker &p, Settings &s) { p.openMenu(1); p.touch(true, 100, 400, 1, s); p.touch(true, 100, 100, 300, s); p.touch(false, 0, 0, 600, s); p.touch(true, 100, 440, 1000, s); p.touch(true, 100, 200, 1300, s); p.touch(false, 0, 0, 1600, s); });
  page("l2", [&](Picker &p, Settings &s) { s.look = "pet"; p.openMenu(1); for (int y = 90; y < 440 && p.list() != Picker::Style; y += 20) { p.openMenu(1); p.touch(true, 100, 400, 1, s); p.touch(true, 100, 100, 300, s); p.touch(false, 0, 0, 600, s); p.touch(true, 100, 440, 1000, s); p.touch(true, 100, 90, 1300, s); p.touch(false, 0, 0, 1600, s); tap(p, s, y); } });
  for (int face = 0; face < 5; face++) for (auto &s : all) {
    Screen sc; sc.begin(lut);
    View w; w.face = (Face)face; w.time = "21:17"; w.cost = "$0.012"; w.context = "1.2K ctx"; w.mode = s.m; w.level = s.level; w.caption = s.cap; w.note = s.note; w.volume = s.vol; w.battery = s.bat; w.charging = s.bat == 64; w.full = s.name == std::string("full"); w.ring = w.charging || w.full;
    if (s.m == Mode::Setup) { w.codeSize = 29; w.code.resize(841); for (int i = 0; i < 841; i++) w.code[i] = (i * 7919 >> 4) & 1; }
    for (int i = 0; i < 60; i++) sc.frame(w, .033f);
    save(sc, (std::string(face == 1 ? "eye-" : face == 2 ? "pet-" : face == 3 ? "holo-" : face == 4 ? "ape-" : "") + s.name).c_str());
  }
}
