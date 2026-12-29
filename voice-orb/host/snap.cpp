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
    for (int k = 0; k < Picker::MODELS; k++) for (size_t i = 1; i < Picker::options(k).size(); i++) p.mark(k, i, i != 3);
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
  page("p2", [&](Picker &p, Settings &s) { s.chat = "mistralai/mistral-large-2512"; p.openMenu(1); tap(p, s, 190); }, "Checking what works here...");
  page("p3", [&](Picker &p, Settings &s) { s.chat = "deepseek/deepseek-v4.1-flash-1214"; p.openMenu(1); tap(p, s, 190); });
  page("p4", [&](Picker &p, Settings &s) { p.openMenu(1); tap(p, s, 400); });
  page("p5", [&](Picker &p, Settings &) { p.openDial(21, 17); });
  page("p6", [&](Picker &p, Settings &s) { p.openMenu(1); p.touch(true, 100, 400, 1, s); p.touch(true, 100, 100, 300, s); p.touch(false, 0, 0, 600, s); tap(p, s, 420); tap(p, s, 240); });
  page("p7", [&](Picker &p, Settings &) { p.openStory(1); });
  { talk.clear(); page("p8", [&](Picker &p, Settings &) { p.openStory(1); }); }
  for (auto &s : all) {
    Screen sc; sc.begin(lut);
    View w; w.time = "21:17"; w.mode = s.m; w.level = s.level; w.caption = s.cap; w.note = s.note; w.volume = s.vol; w.battery = s.bat; w.charging = s.bat == 64; w.full = s.name == std::string("full"); w.ring = w.charging || w.full;
    if (s.m == Mode::Setup) { w.codeSize = 29; w.code.resize(841); for (int i = 0; i < 841; i++) w.code[i] = (i * 7919 >> 4) & 1; }
    for (int i = 0; i < 60; i++) sc.frame(w, .033f);
    save(sc, s.name);
  }
}
