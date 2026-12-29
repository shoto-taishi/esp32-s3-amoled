// Renders the screens to PPM files, to check the look without a board.
#include <stdio.h>
#include "ui.h"
using namespace ui;
int main(int, char **v) {
  static uint32_t lut[Screen::BOX * Screen::BOX];
  static uint16_t px[W * H];
  struct S { const char *name; Mode m; float level; const char *cap, *note; int vol, bat; } all[] = {
    {"idle", Mode::Idle, 0, "Tap to chat, or hold to talk", "", -1, 71},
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
  for (auto &s : all) {
    Screen sc; sc.begin(lut);
    View w; w.mode = s.m; w.level = s.level; w.caption = s.cap; w.note = s.note; w.volume = s.vol; w.battery = s.bat; w.charging = s.bat == 64; w.full = s.name == std::string("full"); w.ring = w.charging || w.full;
    if (s.m == Mode::Setup) { w.codeSize = 29; w.code.resize(841); for (int i = 0; i < 841; i++) w.code[i] = (i * 7919 >> 4) & 1; }
    for (int i = 0; i < 60; i++) sc.frame(w, .033f);
    for (int y = 0; y < H; y += 16) sc.strip(y, 16, px + y * W);
    FILE *f = fopen((std::string(v[1]) + "/" + s.name + ".ppm").c_str(), "wb");
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (uint16_t p : px) { p = p << 8 | p >> 8; uint8_t c[3] = {uint8_t((p >> 11) * 255 / 31), uint8_t((p >> 5 & 63) * 255 / 63), uint8_t((p & 31) * 255 / 31)}; fwrite(c, 3, 1, f); }
    fclose(f);
  }
}
