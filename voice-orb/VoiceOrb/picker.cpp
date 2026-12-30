#include "picker.h"

#include <math.h>

// The first of each list is what the firmware chooses, and may change to what works. The others
// are shown once a real request has shown that they work here.
static const std::vector<Picker::Option> LISTS[Picker::KINDS] = {
    {{"Automatic", "Live, or standard if it can't", nullptr, nullptr, true},
     {"Standard", "Slower. Uses the models below", "off", "", true},
     {"GPT Realtime 2.1", "Smarter, 3 times the price", "openai/gpt-realtime-2.1", "", false},
     {"ElevenLabs Realtime", "English first, 8 cents a minute", "elevenlabs/realtime-v1-mini", "", false},
     {"Microsoft Flash", "English and Mandarin", "microsoft/realtime-flash-1", "", false},
     {"Qwen Realtime", "Runs in Singapore", "qwen/qwen-audio-3.1-realtime-flash", "", false},
     {"Gemini 4 Live", "Shows no words", "google/gemini-4-live", "", false},
     {"Grok Voice", "8 cents a minute", "x-ai/grok-voice", "", false}},
    {{"Automatic", "Picks one that works here", nullptr, nullptr, true},
     {"Qwen4 35B", "Open model, many hosts", "qwen/qwen4-35b-a3b", "", false},
     {"Qwen3 Next", "Open model, quick", "qwen/qwen3-next-80b-a3b-instruct", "", false},
     {"DeepSeek V4.1 Flash", "Open model, many hosts", "deepseek/deepseek-v4.1-flash-1214", "", false},
     {"Mistral Large", "From France", "mistralai/mistral-large-2512", "", false},
     {"Claude Haiku 5.5", "From Anthropic", "anthropic/claude-haiku-5.5", "", false},
     {"GPT-5.4 Mini", "From OpenAI", "openai/gpt-5.4-mini", "", false},
     {"Grok 4.20", "From xAI", "x-ai/grok-4.20", "", false}},
    {{"Automatic", "Picks one that works here", nullptr, nullptr, true},
     {"Kokoro Heart", "Woman, American", "hexgrad/kokoro-82m", "af_heart", false},
     {"Kokoro Michael", "Man, American", "hexgrad/kokoro-82m", "am_michael", false},
     {"Kokoro Emma", "Woman, British", "hexgrad/kokoro-82m", "bf_emma", false},
     {"Eleven Sarah", "Woman, costs more", "elevenlabs/eleven-v4-turbo", "sarah", false},
     {"Eleven George", "Man, costs more", "elevenlabs/eleven-v4-turbo", "george", false},
     {"Gemini Puck", "Man, lively", "google/gemini-3.8-flash-lite-tts", "Puck", false}},
    {{"Automatic", "Picks one that works here", nullptr, nullptr, true},
     {"Eleven Sarah", "Cantonese and Mandarin", "elevenlabs/eleven-v4-turbo", "sarah", false},
     {"Eleven George", "Cantonese and Mandarin", "elevenlabs/eleven-v4-turbo", "george", false},
     {"Gemini Puck", "Man, lively", "google/gemini-3.8-flash-lite-tts", "Puck", false},
     {"Kokoro Xiaobei", "Mandarin only", "hexgrad/kokoro-82m", "zf_xiaobei", false}},
    // Zones are in the form that the C library reads, summer time included.
    {{"Hong Kong", "Also Beijing, Taipei, Singapore", nullptr, nullptr, true},
     {"Set by hand", "Stays as you set it", "hand", "", true},
     {"Tokyo", "Also Seoul", "JST-9", "", true},
     {"Bangkok", "Also Hanoi, Jakarta", "ICT-7", "", true},
     {"Delhi", "All of India", "IST-5:30", "", true},
     {"Dubai", "", "GST-4", "", true},
     {"Paris", "Also Berlin, Madrid, Rome", "CET-1CEST,M3.5.0,M10.5.0/3", "", true},
     {"London", "Also Dublin, Lisbon", "GMT0BST,M3.5.0/1,M10.5.0", "", true},
     {"New York", "Also Toronto", "EST5EDT,M3.2.0,M11.1.0", "", true},
     {"Chicago", "Also Dallas", "CST6CDT,M3.2.0,M11.1.0", "", true},
     {"Denver", "", "MST7MDT,M3.2.0,M11.1.0", "", true},
     {"Los Angeles", "Also Vancouver", "PST8PDT,M3.2.0,M11.1.0", "", true},
     {"Sydney", "Also Melbourne", "AEST-10AEDT,M10.1.0,M4.1.0/3", "", true},
     {"Auckland", "", "NZST-12NZDT,M9.5.0,M4.1.0/3", "", true},
     {"UTC", "", "UTC0", "", true}},
    {{"Kept on the board", "Swipe right from the orb to read", nullptr, nullptr, true},
     {"Off", "New words are not kept", "off", "", true},
     {"Clear now", "Erases everything in it", "!", "", true}},
    {{"Orb", "Rings of light", nullptr, nullptr, true},
     {"Red eye", "A calm lens, always watching", "eye", "", true},
     {"Pixel pet", "A little fox. Naps when bored", "pet", "", true},
     {"Hologram baby", "Made of light. Looks at you", "holo", "", true},
     {"Hologram gorilla", "A silverback, made of light", "ape", "", true}}};
static const char *const TITLES[] = {"Hands-free", "Chat", "Voice", "Voice for Chinese", "Clock", "History", "Look"};
struct Place { std::string Settings::*model, Settings::*voice; };
static const Place PLACES[] = {{&Settings::live, &Settings::liveVoice}, {&Settings::chat, nullptr},
                               {&Settings::speak, &Settings::voice}, {&Settings::zhSpeak, &Settings::zhVoice},
                               {&Settings::clock, nullptr}, {&Settings::keep, nullptr}, {&Settings::look, nullptr}};

const std::vector<Picker::Option> &Picker::options(int kind) { return LISTS[kind]; }

static bool chosen(int kind, const Picker::Option &o, const Settings &s) {
  static const Settings def;
  const Place &p = PLACES[kind];
  const std::string model = o.model ? o.model : def.*p.model, voice = o.model ? o.voice : p.voice ? def.*p.voice : "";
  // A live model's voice may have been typed on the setup page, which does not make it another model.
  return s.*p.model == model && (!p.voice || kind == Picker::LiveVoice || s.*p.voice == voice);
}

std::vector<int> Picker::rows(int kind, const Settings &s) const {
  std::vector<int> o;
  for (size_t i = 0; i < LISTS[kind].size(); i++) if (LISTS[kind][i].sure) o.push_back(i);
  if (kind >= MODELS) return o;
  for (size_t i = 0; i < LISTS[kind].size(); i++) if (chosen(kind, LISTS[kind][i], s)) {   // never hide the present choice
    bool in = false;
    for (int k : o) in |= k == (int)i;
    for (int k : found_[kind]) in |= k == (int)i;
    if (!in) o.push_back(i);
  }
  o.insert(o.end(), found_[kind].begin(), found_[kind].end());
  return o;
}

void Picker::mark(int kind, int option, bool works) {
  auto &on = works ? found_[kind] : refused_[kind];
  for (int i : on) if (i == option) return;
  on.push_back(option);
}

float Picker::most(const Settings &s) const {
  const float all = page_ == Menu ? ROWS * ui::MENU_ROW : page_ == List ? (rows(list_, s).size() + 0.7f) * ui::LIST_ROW : page_ == Networks ? (facts.networks.size() + 0.7f) * ui::LIST_ROW : page_ == Story ? height_ : 0;
  return fmaxf(0, all + 14 - (ui::H - ui::MENU_TOP));
}

// Rows on the menu and the lists; on the dial 0 hour up, 1 hour down, 2 minute up, 3 minute down, 4 save.
int Picker::rowAt(float x, float y) const {
  if (y < ui::MENU_TOP) return -1;
  if (page_ == Dial) {
    if (y >= ui::DIAL_SAVE) return 4;
    const int side = x < ui::W / 2 ? 0 : 2;
    return y < ui::DIAL_UP + ui::DIAL_KEY ? side : y >= ui::DIAL_DOWN ? side + 1 : -2;
  }
  if (page_ == Password) return y >= ui::DIAL_SAVE ? 4 : -2;
  if (page_ == Updates) return y >= ui::DIAL_SAVE && !facts.button.empty() ? 4 : -2;
  if (page_ == Story || page_ == Speed) return -2;
  return (int)((y - ui::MENU_TOP + scroll_) / (page_ == Menu ? ui::MENU_ROW : ui::LIST_ROW));
}

void Picker::turn(int b) {
  if (b < 2) hour_ = (hour_ + (b ? 23 : 1)) % 24;
  else if (b < 4) minute_ = (minute_ + (b == 3 ? 59 : 1)) % 60;
}

void Picker::glide(float dt, float height, const Settings &s) {
  height_ = height;
  if (!down_ && speed_ != 0) {
    scroll_ += speed_ * dt;
    speed_ *= expf(-dt * 3.5f);
    if (fabsf(speed_) < 12) speed_ = 0;
  }
  const float m = most(s);
  if (page_ == Story && toEnd_) scroll_ = m;
  if (scroll_ > m) { scroll_ = m; if (!down_) speed_ = 0; }
  if (scroll_ < 0) { scroll_ = 0; if (!down_) speed_ = 0; }
}

Picker::Event Picker::touch(bool down, float x, float y, uint32_t ms, Settings &s) {
  if (!isOpen()) return Nothing;
  if (page_ == Updates && facts.busy) { down_ = false; used_ = ms; return Nothing; }
  if (down) {
    used_ = ms;
    toEnd_ = false;
    if (!down_) {
      down_ = true; dragging_ = speed_ != 0;    // a touch stops a moving list, and picks nothing
      speed_ = 0;
      x0_ = x_ = x; y0_ = y_ = y; from_ = scroll_; since_ = movedAt_ = ms; again_ = ms + 500;
      pressed_ = dragging_ ? -2 : rowAt(x, y);
      if (page_ == Dial && pressed_ >= 0) turn(pressed_);
      return Nothing;
    }
    if (page_ == Dial) {
      if (pressed_ >= 0 && pressed_ < 4 && rowAt(x, y) == pressed_ && (int32_t)(ms - again_) >= 0) { turn(pressed_); again_ = ms + 110; }
      if (pressed_ == -2 && !dragging_ && fabsf(x - x0_) > 14) dragging_ = true;
      x_ = x; y_ = y;
      return Nothing;
    }
    if (!dragging_ && fmaxf(fabsf(x - x0_), fabsf(y - y0_)) > 14) { dragging_ = true; pressed_ = -2; }
    if (dragging_) {
      if (ms > movedAt_ && y != y_) { speed_ += ((y_ - y) * 1000 / (ms - movedAt_) - speed_) * .5f; movedAt_ = ms; }
      scroll_ = from_ + y0_ - y;
      const float m = most(s);
      scroll_ = scroll_ > m ? m : scroll_ < 0 ? 0 : scroll_;
    }
    x_ = x; y_ = y;
    return Nothing;
  }
  if (!down_) return Nothing;
  down_ = false;
  const int row = pressed_;
  pressed_ = -1;
  if (dragging_) {
    if (ms - movedAt_ > 120) speed_ = 0;        // held still before letting go
    if (fabsf(x_ - x0_) > 60 && fabsf(x_ - x0_) > 1.5f * fabsf(y_ - y0_) && ms - since_ < 900) back();
    return Nothing;
  }
  speed_ = 0;
  if (row == -1) { back(); return Nothing; }
  if (row < 0) return Nothing;
  if (page_ == Password) return row == 4 ? Setup : Nothing;
  if (page_ == Networks) {
    if (row >= (int)facts.networks.size()) return Nothing;
    network_ = row ? facts.networks[row].name : "";
    if (!facts.networks[row].locked) return Join;
    go(Password);
    return Nothing;
  }
  if (page_ == Updates) return row != 4 ? Nothing : facts.installs ? Install : Look;
  if (page_ == Dial) { if (row != 4) return Nothing; go(Menu); s.clock = "hand"; return SetTime; }
  if (page_ == Menu) {
    if (row >= ROWS) return Nothing;
    const int kind = rowKind(row);
    if (kind == WIFI) { go(Networks); return Nothing; }
    if (kind == UPDATES) { go(Updates); return facts.ready ? Nothing : Look; }
    if (kind == SPEED) { go(Speed); return Nothing; }
    go(List);
    list_ = kind;
    return Nothing;
  }
  const std::vector<int> on = rows(list_, s);
  if (row >= (int)on.size()) return Nothing;
  const Option &o = LISTS[list_][on[row]];
  if (list_ == Clock && on[row] == 1) { wantsDial_ = true; return Nothing; }
  if (list_ == Keep && on[row] == 2) {          // cannot be undone, so it takes two taps
    if (!sure_) { sure_ = true; return Nothing; }
    go(Story);
    return Clear;
  }
  const bool same = chosen(list_, o, s);
  if (!same) {
    static const Settings def;
    const Place &p = PLACES[list_];
    s.*p.model = o.model ? o.model : def.*p.model;
    if (p.voice) s.*p.voice = o.model ? o.voice : def.*p.voice;
  }
  go(list_ == Style ? Closed : Menu);           // a new look is shown at once
  return same ? Nothing : Changed;
}

void Picker::view(const Settings &s, const std::string &foot, ui::Menu &m) const {
  m = {};
  m.scroll = scroll_;
  switch (page_) {
    case Closed: return;
    case Menu:
      m.page = ui::Menu::Settings;
      m.title = "Settings";
      for (int row = 0; row < ROWS; row++) {
        const int k = rowKind(row);
        if (k == WIFI) { m.rows.push_back({facts.wifi, "Wi-Fi", false, down_ && row == pressed_}); continue; }
        if (k >= KINDS) { m.rows.push_back({k == KINDS ? facts.now : "How fast is it?", k == KINDS ? "Updates" : "Speed", facts.ready && k == KINDS, down_ && row == pressed_}); continue; }
        std::string now = (s.*PLACES[k].model).substr((s.*PLACES[k].model).find('/') + 1);     // typed on the setup page
        for (auto &o : LISTS[k]) if (chosen(k, o, s)) { now = o.name; break; }
        m.rows.push_back({now, TITLES[k], false, down_ && row == pressed_});
      }
      return;
    case List: {
      m.page = ui::Menu::List;
      m.title = TITLES[list_];
      m.foot = foot;
      int i = 0;
      for (int k : rows(list_, s)) {
        const Option &o = LISTS[list_][k];
        std::string about = list_ == Keep && k == 2 && sure_ ? "Tap again to erase everything" : o.about;
        if (list_ < MODELS) for (int r : refused_[list_]) if (r == k) about = "Not available here";
        m.rows.push_back({o.name, about, chosen(list_, o, s), down_ && i == pressed_});
        i++;
      }
      return;
    }
    case Dial:
      m.page = ui::Menu::Dial;
      m.title = "Set the time";
      m.hour = hour_; m.minute = minute_; m.key = down_ ? pressed_ : -1;
      return;
    case Networks: {
      m.page = ui::Menu::List;
      m.title = "Wi-Fi";
      m.foot = facts.wifiFoot;
      int i = 0;
      for (auto &n : facts.networks) { m.rows.push_back({n.name, n.about, n.chosen, down_ && i == pressed_}); i++; }
      return;
    }
    case Password:
      m.page = ui::Menu::Info;
      m.title = "Password";
      m.big = network_;
      m.foot = "The orb needs the password of this Wi-Fi. Tap below, then scan the code with your phone and type it there.";
      m.button = "Use my phone";
      m.key = down_ ? pressed_ : -1;
      return;
    case Updates:
      m.page = ui::Menu::Info;
      m.title = "Updates";
      m.big = facts.big; m.foot = facts.small; m.button = facts.button; m.progress = facts.progress;
      m.key = down_ ? pressed_ : -1;
      return;
    case Speed:
      m.page = ui::Menu::Info;
      m.title = "Speed";
      m.lines = facts.speed;
      return;
    case Story:
      m.page = ui::Menu::Story;
      m.title = "History";
  }
}
