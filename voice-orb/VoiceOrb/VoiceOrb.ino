// Voice Orb: talk to any OpenRouter model on the Waveshare ESP32-S3-Touch-AMOLED-1.8.
//
//   Tap               start a hands-free chat; tap again to end it
//   Tap while it talks   stop the answer
//   Hold the screen   ask one question, let go to send
//   Swipe up / down   volume
//   Swipe left        settings: models, voices, clock, history, updates, speed
//   Swipe right       what was said
//   PWR               screen off or on; touch does nothing while it is off
//   BOOT              start a new conversation
//   Hold BOOT 2 s     setup page (Wi-Fi, OpenRouter key, models)
//
// Arduino IDE: board "ESP32S3 Dev Module", Flash 16MB, Partition "16M Flash
// (3MB APP/9.9MB FATFS)" (partitions.csv here replaces it), PSRAM "OPI PSRAM", USB CDC On Boot "Enabled".

#include <Preferences.h>
#include <WiFi.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <esp_netif_net_stack.h>
#include <lwip/dhcp.h>
#include <atomic>
#include <deque>
#include <sys/time.h>
#include <time.h>

#include "audio.h"
#include "board.h"
#include "clock.h"
#include "diary.h"
#include "known.h"
#include "live.h"
#include "net.h"
#include "openrouter.h"
#include "perf.h"
#include "picker.h"
#include "portal.h"
#include "speech.h"
#include "ui.h"
#include "update.h"
#include "usage.h"
#include "version.h"

constexpr uint8_t BRIGHT = 210, DIM = 45;
constexpr uint32_t DIM_AFTER = 45 * 1000, OFF_ON_BATTERY = 3 * 60 * 1000, OFF_ON_USB = 10 * 60 * 1000;
#ifndef POWER_OFF_AFTER                         // asleep on battery for this long: switch off altogether
#define POWER_OFF_AFTER (4 * 3600 * 1000UL)
#endif

static Settings settings;
static ui::Screen screen;
static bool setupMode = false, soundOk = false;
static int volume = 65;

// A new press starts a new turn, and everything still busy with an older one gives up.
static std::atomic<uint32_t> turn{0};
static Cancel staleAfter(uint32_t mine) { return [mine] { return turn != mine; }; }

// ---- Shared between the tasks, under `shared` ---------------------------------------
static SemaphoreHandle_t shared;
struct Hold { Hold() { xSemaphoreTake(shared, portMAX_DELAY); } ~Hold() { xSemaphoreGive(shared); } };
static struct { uint32_t turn = 0; const int16_t *pcm = nullptr; size_t samples = 0; } question;
struct Line { uint32_t turn; std::string text; bool cantonese; };       // empty text: that was the last line
static std::deque<Line> lines;
static struct { uint32_t turn = 0; std::string heard, trouble; bool busy = false; } status;
static std::atomic<bool> forget{false}, checkWanted{false};
enum : int { NoUpdate, LookForUpdate, InstallUpdate };
static std::atomic<int> updateWanted{NoUpdate};
static std::atomic<bool> updatesWork{false};    // this version could read the list of updates
static std::atomic<bool> borrowed{false}, badAddress{false};        // the Wi-Fi address was kept from before a sleep
static TaskHandle_t brainTask, voiceTask;
static std::atomic<bool> brainBusy{false}, voiceBusy{false};        // the board does not sleep meanwhile
static std::atomic<bool> brainDrop{false}, voiceDrop{false};        // the Wi-Fi was off: their connections are gone
static std::atomic<uint32_t> rejoinAt{0};       // after a sleep the Wi-Fi takes a second or two
static bool rejoining() { return rejoinAt && millis() - rejoinAt < 12000; }
static bool online(const Cancel &c) {           // waits for it
  while (WiFi.status() != WL_CONNECTED && rejoining() && !c()) delay(30);
  return WiFi.status() == WL_CONNECTED;
}
static Settings current() { Hold h; return settings; }          // the picker may change them at any time

// The picker asks the brain which models answer from here. Results come back in `tested`.
static std::atomic<int> listWanted{-1};
static struct { std::vector<uint8_t> state[Picker::KINDS]; uint32_t at[Picker::KINDS] = {}; std::string word; } tested;   // under `shared`
enum : uint8_t { Untried, Answers, Refuses };

// Hands-free: the board listens, answers and listens again until the user taps. The live
// connection does all of that at once. Without it, the three usual requests take turns.
enum class Free { Off, Live, Steps };
static std::atomic<Free> handsFree{Free::Off};
enum class Side { Connecting, Waiting, Talking, Thinking };
static std::atomic<Side> side{Side::Connecting};    // what a live conversation is doing
static std::atomic<uint32_t> cutAt{0};              // how much of an answer was heard before a tap, in ms
static std::atomic<uint32_t> heardAt{0};            // when somebody last spoke, or it did
static std::atomic<bool> moved{false};                          // joined a Wi-Fi network: what was refused may work now
static struct { std::string problem, bye; uint32_t problemAt = 0; } freeText;           // under `shared`
constexpr uint32_t QUIET_END = 30 * 1000, LONGEST = 15 * 60 * 1000;

// ---- What was said -----------------------------------------------------------------------
struct Said : Diary::Entry { bool waits, saved; };      // waits: its words are still being written down
static struct { Diary diary; std::vector<Said> all; uint32_t version = 1; } talk;     // under `shared`

static bool keeps() { Hold h; return settings.keep != "off"; }
static uint32_t remember(bool orb, const std::string &text, bool waits = false) {
  if (!keeps() || (text.empty() && !waits)) return 0;
  const uint32_t t = time(nullptr);
  Hold h;
  const uint32_t id = talk.diary.nextId();
  Said s;
  s.id = id; s.at = t; s.orb = orb; s.text = Diary::fit(text); s.waits = waits; s.saved = false;
  talk.all.push_back(s);
  if (talk.all.size() > Diary::KEPT) talk.all.erase(talk.all.begin());
  talk.version++;
  return id;
}
static void fillIn(uint32_t id, const std::string &text) {      // nothing heard after all: it goes
  Hold h;
  for (size_t i = 0; i < talk.all.size(); i++) if (talk.all[i].id == id) {
    if (text.empty()) talk.all.erase(talk.all.begin() + i);
    else { talk.all[i].text = Diary::fit(text); talk.all[i].waits = false; }
    talk.version++;
    return;
  }
}
static std::string wordsOf(uint32_t id) {
  Hold h;
  for (auto &s : talk.all) if (s.id == id) return std::string(s.text.data(), s.text.size());
  return "";
}

// Most live models do not write down what the user said, so the voice task has it done meanwhile.
static struct { uint32_t id = 0; int16_t *pcm = nullptr; size_t samples = 0; uint32_t talk = 0; } dictation;        // under `shared`

static void saveTalk(bool now = false);

// ---- What it costs -----------------------------------------------------------------------
static Usage usage;                             // under `shared`
static uint32_t thisTalk() { Hold h; return usage.talk(); }
static Till tillOf(uint32_t talk) {             // for the requests of one conversation
  return [talk](const Bill &b) {
    Hold h;
    usage.add(talk, b.dollars, b.context);
    if (!b.later.empty()) usage.owe(talk, b.later, millis());
  };
}
static void startOver() {                       // the next question begins a new conversation
  forget = true;
  Hold h;
  usage.startOver();
}
// Asks for one price that is due. Returns false when there is nothing to ask now.
static bool askPrice(Http &http, const Cancel &c) {
  Usage::Owed o;
  { Hold h; if (status.busy || !usage.due(millis(), o)) return false; }        // the next sentence must not wait for this
  double dollars = 0;
  const int st = costOf(http, current(), o.id, c, dollars);
  if (!st && c()) return true;                  // something more urgent: ask again after it
  Serial.printf("cost: %s\n", st == 200 ? std::to_string(dollars).c_str() : ("not known yet, " + std::to_string(st)).c_str());
  Hold h;
  if (st == 200) usage.paid(o, dollars); else usage.later(o, millis());
  return true;
}

// The time as a server gave it, for the main loop to set the clock by.
static std::atomic<uint32_t> serverTime{0}, serverTimeAt{0};
static void noteTime(const Http &http) {
  if (!http.date()) return;
  serverTimeAt = millis();
  serverTime = http.date();
}

static void trouble(uint32_t t, const std::string &e) {
  if (e.empty()) return;                        // the user moved on
  Serial.printf("trouble: %s\n", e.c_str());
  Hold h;
  if (t == turn) status.trouble = e;
}

static uint32_t newTurn() {
  const uint32_t t = ++turn;
  audio::newTurn(t);
  Hold h;
  status = {};
  status.turn = t;
  return t;
}

// ---- A live conversation, until the user ends it -----------------------------------------
// Returns false when the live connection is of no use, so that the usual requests take over.
static bool converse(OpenRouterLink &link, Http &http, History &history) {
  static Live live(link);
  static std::string refused;                   // this model said no: do not ask again for a while
  static uint32_t refusedAt = 0;
  const Cancel ended = [] { return handsFree != Free::Live; };
  const Settings settings = current();
  auto giveUp = [&](const std::string &why) {
    Serial.printf("live: %s\n", why.c_str());
    Hold h;
    freeText.problem = why;
    freeText.problemAt = millis();
    return false;
  };
  static std::string asked;
  if (settings.live == "off" || settings.live.empty()) return false;
  if (moved.exchange(false) || asked != settings.live) refused.clear();
  asked = settings.live;
  if (!refused.empty() && millis() - refusedAt < 10 * 60 * 1000) return giveUp(refused);

  bool bare = false;
  const uint32_t begun = millis(), talkNow = thisTalk();
  for (int failures = 0; failures < 3 && !ended();) {
    side = Side::Connecting;
    const uint32_t t0 = millis();
    http.warmUp();
    const int st = live.open(settings, history, http.handOver(), bare, ended);
    if (ended()) { live.close(); break; }
    if (st != 101) {
      std::string why = live.whyRefused(st);
      if (st == 403 || st == 404) {
        Serial.printf("live: %s\n", why.c_str());
        why = settings.live == Settings().live ? "Live voice is not available here. Using standard speed."
              : settings.live.substr(settings.live.find('/') + 1) + " is not available here. Swipe left to choose another.";
      }
      if (st >= 400 && st < 500 && st != 429) { refused = why; refusedAt = millis(); return giveUp(why); }
      if (++failures > 1) return giveUp(why);
      continue;
    }
    perf::liveMs = millis() - t0;
    Serial.printf("live: open in %lu ms\n", (unsigned long)perf::liveMs);
    link.patience(15);
    side = Side::Waiting;
    heardAt = millis();

    static int16_t block[960];                  // 40 ms
    uint32_t mine = turn, sentAt = 0, stoppedAt = 0;
    bool taking = false, sounded = false;       // an answer is arriving; its sound has begun
    bool micOpen = true, playingOut = false;    // playingOut: all has arrived, not all was heard
    size_t have = 0;
    std::string words, heard, piece;
    Chunker cut;
    audio::Captions captions;
    float spoken = 0;                           // where the next caption starts, estimated from the text so far
    uint32_t samples = 0;
    LiveEvent e;
    int r = 0;
    float counted = 0;                          // of this connection's running cost
    auto count = [&] {
      if (live.dollars == counted && !live.context) return;
      Hold h;
      usage.add(talkNow, live.dollars - counted, live.context);
      counted = live.dollars;
      live.context = 0;
    };
    auto caption = [&](bool finished) {
      bool added = false;
      while (cut.next(piece, finished)) {
        captions.push_back({(uint32_t)spoken, piece});
        added = true;
        for (size_t i = 0; i < piece.size(); i++)   // about 15 letters or 4.5 Chinese characters a second
          if (((uint8_t)piece[i] & 0xC0) != 0x80) spoken += (uint8_t)piece[i] >= 0xE3 ? 24000 / 4.5f : 24000 / 15.0f;
      }
      if (finished && spoken > 0 && samples) {  // now the true length is known
        const float k = samples / spoken;
        for (auto &c : captions) c.first = (uint32_t)(c.first * k);
        added = true;
      }
      if (added) audio::script(mine, captions);
    };
    // What went to the model lately, to have the question written down.
    constexpr size_t EAR = 16000 * 30;
    static int16_t *ears = (int16_t *)ps_malloc(EAR * 2);
    size_t earAt = 0, earFrom = 0;
    uint32_t question = 0;                      // its place in the history
    Down24to16 down;
    const bool dictate = ears && !Live::hears(settings) && keeps();
    auto keep = [&] {                           // remember it for the next connection
      if (words.empty()) return;
      if (heard.empty() && question) heard = wordsOf(question);
      history.add("user", heard.empty() ? "(spoken)" : heard);
      history.add("assistant", plain(words));
      remember(true, plain(words));
      question = 0;
      words.clear(); heard.clear();
    };

    while (!ended()) {
      // The board has no echo canceller, so it does not listen while it speaks.
      const bool talking = audio::sounding() || (taking && sounded);
      if (talking) heardAt = millis();
      std::string c; float l;
      const bool open = !talking && audio::state(c, l) != audio::State::Playing;
      if (open != micOpen) { micOpen = open; have = 0; audio::stream(open); if (open && !taking) side = Side::Waiting; }
      bool sent = true;
      if (micOpen) {
        for (int i = 0; i < 8 && sent; i++) {   // after connecting there may be some to catch up on
          have += audio::streamed(block + have, 960 - have);
          if (have < 960) break;
          sent = live.sound(block, 960);
          if (dictate) {
            int16_t low[656];
            const size_t n = down.run(block, 960, low);
            for (size_t k = 0; k < n; k++) ears[earAt++ % EAR] = low[k];
          }
          have = 0; sentAt = millis();
        }
      } else if (millis() - sentAt > 15000) {   // a long answer must not look like a dead line
        static const int16_t none[960] = {};
        sent = live.sound(none, 960);
        sentAt = millis();
      }
      if (!sent) { r = -1; break; }

      if (playingOut && turn == mine && !talking) playingOut = false;
      if ((taking || playingOut) && turn != mine) {             // tapped: the user has heard enough
        live.stopAnswer(samples / 24 < cutAt ? samples / 24 : cutAt.load(), taking);
        keep();
        taking = sounded = playingOut = false;
        side = Side::Waiting;
      }
      for (int i = 0; i < 20 && !ended() && (r = live.poll(e)) > 0; i++) switch (e.kind) {
        case LiveEvent::SpeechStart:
          heardAt = millis();
          if (taking) { keep(); taking = sounded = false; }     // the server has dropped its answer
          mine = newTurn();
          earFrom = earAt > 16000 ? earAt - 16000 : 0;          // the server notices a little late
          side = Side::Talking;
          break;
        case LiveEvent::SpeechEnd:
          heardAt = stoppedAt = millis();
          perf::asked(audio::lastVoice(), true);
          if (side == Side::Talking) side = Side::Thinking;
          if (dictate && earAt > earFrom + 3200) {
            if (earAt - earFrom > EAR) earFrom = earAt - EAR;
            const size_t n = earAt - earFrom;
            int16_t *copy = (int16_t *)ps_malloc(n * 2);
            if (!copy) break;
            for (size_t k = 0; k < n; k++) copy[k] = ears[(earFrom + k) % EAR];
            question = remember(false, "", true);
            uint32_t lost = 0;
            {
              Hold h;
              if (dictation.pcm) { free(dictation.pcm); lost = dictation.id; }
              dictation = {question, copy, n, talkNow};
            }
            if (lost) fillIn(lost, "");
            xTaskNotifyGive(voiceTask);
          }
          break;
        case LiveEvent::Heard: {
          heard = e.text;
          if (!question) question = remember(false, heard); else fillIn(question, heard);
          Hold h;
          status.heard = heard;
          break;
        }
        case LiveEvent::Begin:
          mine = newTurn();
          { Hold h; status.heard = heard; }
          taking = true; sounded = false;
          words.clear(); captions.clear(); cut = Chunker(); spoken = 0; samples = 0;
          side = Side::Thinking;
          break;
        case LiveEvent::Words:
          if (!taking) break;
          words += e.text; cut.add(e.text);
          caption(false);
          break;
        case LiveEvent::Sound:
          if (!taking) break;
          if (!sounded) {
            sounded = true;
            micOpen = false; have = 0;
            audio::stream(false);
            if (captions.empty()) audio::script(mine, {{0, " "}});
            if (stoppedAt) Serial.printf("live: first sound %lu ms after the question\n", (unsigned long)(millis() - stoppedAt));
          }
          samples += e.text.size() / 2;
          heardAt = millis();
          audio::play(mine, (const int16_t *)e.text.data(), e.text.size() / 2, [&] { return turn != mine || ended(); });
          break;
        case LiveEvent::Failed:
          trouble(turn, e.text.empty() ? "The live voice could not answer." : e.text);
          // fall through
        case LiveEvent::Done:
          if (!taking) break;
          caption(true);
          audio::finish(mine);
          keep();
          if (!sounded) side = Side::Waiting;
          playingOut = sounded;
          taking = sounded = false;
          failures = 0;
          break;
        default: break;
      }
      count();
      if (r < 0) break;
      if (millis() - heardAt > QUIET_END || millis() - begun > LONGEST) {
        Hold h;
        freeText.bye = "Chat ended. Tap to chat again.";
        handsFree = Free::Off;
      }
    }
    audio::finish(mine);
    keep();
    const float dollars = live.dollars;
    if (r < 0) {
      const std::string why = live.whyClosed();
      Serial.printf("live: closed, %s\n", why.c_str());
      live.close();
      if (!live.answered) {
        if (bare || ++failures > 1) return giveUp(why);
        bare = true;                            // perhaps it disliked a setting
      }
    } else live.close();
    if (dollars > 0) Serial.printf("live: about $%.3f\n", dollars);
    if (ended() && dollars >= .005f) {
      char b[64];
      snprintf(b, sizeof b, "Chat ended, about $%.2f", dollars);
      Hold h;
      freeText.bye = b;
    }
  }
  if (!ended()) return giveUp("The live connection kept dropping.");
  return true;
}

// Tries each model of a list with a tiny request, so that the list shows what works with this
// key, its privacy rules and this country.
static void tryList(OpenRouterLink &link, Http &http, int kind) {
  static Live live(link);
  const Settings s = current();
  const auto &all = Picker::options(kind);
  const Cancel gone = [kind] { return listWanted != kind; };
  {
    Hold h;
    if (moved.load() || tested.state[kind].size() != all.size() || millis() - tested.at[kind] > 3600 * 1000) {
      tested.state[kind].assign(all.size(), Untried);
      tested.at[kind] = millis();
    }
    tested.word = "Checking what works here...";
  }
  std::string word;
  for (size_t i = 0; i < all.size() && !gone(); i++) {
    { Hold h; if (tested.state[kind][i] != Untried) continue; }
    if (all[i].sure) continue;
    int st;
    if (kind == Picker::LiveVoice) { http.warmUp(); st = live.check(s, all[i].model, http.handOver(), gone); }
    else if (kind == Picker::Chat) st = tryChat(http, s, all[i].model, gone);
    else st = tryVoice(http, s, all[i].model, all[i].voice, kind == Picker::ChineseVoice, gone);
    if (gone()) break;
    Serial.printf("try %s %s: %d\n", all[i].model, all[i].voice, st);
    if (st == 401) { word = "The key was not accepted"; break; }
    if (st == 402) { word = kind == Picker::LiveVoice ? "Live models need $1 of credit" : "No credit left"; break; }
    if (!st) { word = "Some did not answer"; continue; }
    if (st == 429 || st >= 500) continue;       // busy: try again next time
    Hold h;
    tested.state[kind][i] = st == 200 || st == 101 ? Answers : Refuses;
  }
  Hold h;
  if (!gone()) tested.word = word;
}

// Why each network could not be joined, from the Wi-Fi driver's own words. Under `shared`.
static std::vector<std::pair<std::string, WifiFail>> fails;
static std::atomic<uint32_t> joinedAt{0};       // the password was accepted, an address is still to come
static std::atomic<bool> noInternet{false};     // joined, but nothing answers
static void wifiSays(const std::string &ssid, WifiFail f) {     // None: it worked
  Hold h;
  for (size_t i = 0; i < fails.size(); i++) if (fails[i].first == ssid) { fails.erase(fails.begin() + i); break; }
  if (f != WifiFail::None) fails.push_back({ssid, f});
}
static WifiFail failOf(const std::string &ssid) { Hold h; for (auto &f : fails) if (f.first == ssid) return f.second; return WifiFail::None; }
static void wifiLost(const std::string &ssid, int reason) {
  joinedAt = 0;
  if (reason == 8 || ssid.empty()) return;      // we left it ourselves
  Serial.printf("wifi: %s, reason %d\n", ssid.c_str(), reason);
  wifiSays(ssid, wifiFail(reason));
}

// ---- Listens to the question and thinks of the answer ------------------------------------
static void brain(void *) {
  static OpenRouterLink link;
  static Http http(link);
  static History history;
  for (;;) {
    brainBusy = false;
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    brainBusy = true;
    if (brainDrop.exchange(false)) http.close();
    link.patience(100);
    if (const int what = updateWanted.exchange(NoUpdate)) {
      http.close();                             // one connection at a time here
      if (what == LookForUpdate) { if (update::check()) updatesWork = true; }
      else update::install([] { saveTalk(true); });
      xTaskNotifyGive(brainTask);               // something else may have been asked meanwhile
      continue;
    }
    if (const int kind = listWanted; kind >= 0) {
      if (WiFi.status() == WL_CONNECTED) tryList(link, http, kind);
      else { Hold h; tested.word = "Not on the Wi-Fi yet"; }
      if (listWanted != kind) xTaskNotifyGive(brainTask);
      continue;
    }
    if (handsFree == Free::Live) {
      if (forget.exchange(false)) history.clear();
      online([] { return handsFree != Free::Live; });
      const bool fine = converse(link, http, history);
      http.close();                             // so that the next request starts a fresh connection
      link.patience(100);
      audio::stream(false);
      Free was = Free::Live;
      if (!fine) handsFree.compare_exchange_strong(was, Free::Steps);
      if (handsFree != Free::Live) http.warmUp();
      else xTaskNotifyGive(brainTask);          // tapped off and on again meanwhile
      continue;
    }
    if (WiFi.status() == WL_CONNECTED) {
      if (checkWanted.exchange(false)) {
        std::string e;
        if (!checkKey(http, current(), e)) {
          if (borrowed && !http.date()) badAddress = true;              // no answer at all: ask for a new address first
          else if (e.compare(0, 9, "No answer") == 0) noInternet = true;
          else trouble(turn, e);
        } else noInternet = false;
        noteTime(http);
      } else http.warmUp();                     // pressed: connect while the user talks
    }
    uint32_t t;
    const int16_t *pcm;
    size_t n, start = 0;
    {
      Hold h;
      t = question.turn; pcm = question.pcm; n = question.samples;
      question.pcm = nullptr;
    }
    if (!pcm || t != turn) continue;
    if (forget.exchange(false)) history.clear();

    const Cancel stale = staleAfter(t);
    const Till till = tillOf(thisTalk());
    const bool on = online(stale);
    const Settings settings = current();
    std::string text, error;
    const uint32_t t0 = millis();
    bool ok = prepare((int16_t *)pcm, start, n);
    if (!ok && handsFree == Free::Off) error = "I didn't hear anything. Hold the screen while you talk.";
    if (!on) { ok = false; error = "Not on the Wi-Fi, so I couldn't send that. Tap to choose a network."; }
    ok = ok && transcribe(http, settings, pcm + start, n, stale, text, error, till);
    if (ok) noteTime(http);
    if (ok && text.empty()) { ok = false; error = handsFree == Free::Off ? "I didn't catch that." : ""; }
    const uint32_t t1 = millis();
    if (ok) {
      { Hold h; if (t == turn) status.heard = text; }
      history.add("user", text);
      remember(false, text);
      Chunker cut;
      std::string reply, piece;
      static bool cantonese = false;            // stays on through short answers that could be either
      if (isCantonese(text)) cantonese = true;
      else if (hasHan(text) && text.size() >= 36) cantonese = false;
      uint32_t first = 0;
      auto speakReady = [&](bool finished) {
        while (cut.next(piece, finished)) {
          if (!first) first = millis();
          if (isCantonese(reply)) cantonese = true;
          { Hold h; lines.push_back({t, piece, cantonese}); }
          xTaskNotifyGive(voiceTask);
        }
      };
      ok = chat(http, settings, history, stale, [&](const std::string &d) { reply += d; cut.add(d); speakReady(false); }, error, till);
      if (ok) speakReady(true);
      if (hasHan(reply) && !isCantonese(reply) && reply.size() >= 60) cantonese = false;
      if (reply.empty()) history.dropLast(); else { history.add("assistant", reply); remember(true, plain(reply)); }
      perf::hearing.add(t1 - t0);
      if (first) perf::thinking.add(first - t1);
      Serial.printf("heard in %lu ms, first words %lu ms later, reply %lu ms\n", (unsigned long)(t1 - t0),
                    (unsigned long)(first ? first - t1 : 0), (unsigned long)(millis() - t1));
    }
    if (!ok) trouble(t, error);
    { Hold h; lines.push_back({t, "", false}); }
    xTaskNotifyGive(voiceTask);
  }
}

// ---- Turns each line into sound while the next ones are still being written ---------------
static void speaker(void *) {
  static OpenRouterLink link;
  static Http http(link);
  for (;;) {
    Line l;
    bool have = false;
    {
      Hold h;
      while (!lines.empty() && lines.front().turn != turn) lines.pop_front();
      if (!lines.empty()) { l = lines.front(); lines.pop_front(); have = true; }
    }
    if (!have) {
      uint32_t id = 0, talkThen = 0;
      int16_t *pcm = nullptr;
      size_t n = 0, start = 0;
      { Hold h; id = dictation.id; pcm = dictation.pcm; n = dictation.samples; talkThen = dictation.talk; dictation = {}; }
      if (pcm) {
        std::string text, error;
        if (id && prepare(pcm, start, n)) {
          transcribe(http, current(), pcm + start, n, [] { Hold h; return !lines.empty(); }, text, error, tillOf(talkThen));
          noteTime(http);
          Serial.printf("history: %s\n", !text.empty() ? "written down" : error.empty() ? "no words" : error.c_str());
        }
        free(pcm);
        if (id) fillIn(id, text);
        continue;
      }
      // Nothing to say: find out what the last answers cost. A new question comes first.
      const uint32_t now = turn;
      if (WiFi.status() == WL_CONNECTED && !voiceDrop && askPrice(http, [now] { if (turn != now) return true; Hold h; return !lines.empty(); })) continue;
      bool waiting;
      { Hold h; waiting = usage.waiting(); }
      voiceBusy = false;
      const bool called = ulTaskNotifyTake(pdTRUE, waiting ? pdMS_TO_TICKS(500) : portMAX_DELAY);
      voiceBusy = true;
      if (voiceDrop.exchange(false)) http.close();
      if (called && WiFi.status() == WL_CONNECTED) http.warmUp();
      continue;
    }
    if (l.text.empty()) {
      audio::finish(l.turn);
      Hold h;
      if (l.turn == turn) status.busy = false;
      continue;
    }
    const Cancel stale = staleAfter(l.turn);
    const Till till = tillOf(thisTalk());
    const Settings settings = current();
    std::string error;
    audio::mark(l.turn, l.text);
    const uint32_t t0 = millis();
    uint32_t first = 0;
    const bool ok = say(http, settings, l.text, stale, [&](const int16_t *p, size_t n) {
      if (!first) first = millis();
      return audio::play(l.turn, p, n, stale);
    }, error, l.cantonese, till);
    if (first) perf::speaking.add(first - t0);
    Serial.printf("voice: %s, first sound %lu ms, all %lu ms\n", ok ? "ok" : "stopped",
                  (unsigned long)(first ? first - t0 : 0), (unsigned long)(millis() - t0));
    if (!ok) trouble(l.turn, error);
  }
}

// ---- Screen, touch and buttons ------------------------------------------------------------
static uint32_t lastActive = 0;
static std::string notice;                      // a passing message
static uint32_t noticeUntil = 0, volumeUntil = 0;
static bool listening = false;
static bool screenOff = false;                  // off for any reason
static bool dark = false;                       // switched off with PWR

static const char *const IDLE = "Tap to chat, or hold to talk";
static void flash(const char *text, uint32_t ms) { notice = text; noticeUntil = millis() + ms; }

static void startListening() {
  newTurn();
  audio::startRecording();
  listening = true;
  xTaskNotifyGive(brainTask);
  xTaskNotifyGive(voiceTask);
}

static void sendQuestion() {
  listening = false;
  if (handsFree == Free::Off) perf::asked(millis(), false); else perf::asked(audio::lastVoice(), true);
  size_t n;
  const int16_t *p = audio::stopRecording(n);
  {
    Hold h;
    question = {turn, p, n};
    status.busy = true;
  }
  xTaskNotifyGive(brainTask);
}

static bool answering() {
  Hold h;
  return status.busy;
}

static void stopFree(const char *text) {
  if (handsFree == Free::Off) return;
  const bool steps = handsFree == Free::Steps;
  handsFree = Free::Off;
  if (steps && listening) { size_t n; listening = false; audio::stopRecording(n); }
  if (text) flash(text, 2500);
  audio::stream(false);
  newTurn();
}

static Picker picker;
static uint32_t freeAt = 0;
static void startFree() {
  if (WiFi.status() != WL_CONNECTED && !rejoining()) { picker.openNetworks(millis()); return; }
  newTurn();
  noticeUntil = millis();
  { Hold h; freeText = {}; }
  heardAt = freeAt = millis();
  side = Side::Connecting;
  audio::stream(true);                          // what is said while it connects is not lost
  handsFree = Free::Live;
  xTaskNotifyGive(brainTask);
  xTaskNotifyGive(voiceTask);
}

// Hands-free with the usual requests: listens for a pause, sends, waits for the answer to end.
static void runSteps() {
  static uint32_t quietFrom = 0;
  static bool spoke = false;
  if (handsFree != Free::Steps) return;
  std::string c; float l;
  if (listening) {
    const audio::Ear ear = audio::ear();
    if (ear != audio::Ear::Waiting) heardAt = millis();
    if (ear == audio::Ear::Talking && !spoke) {  // connect while the user talks
      spoke = true;
      xTaskNotifyGive(brainTask); xTaskNotifyGive(voiceTask);
    }
    if (ear == audio::Ear::Done || audio::recorded() + 400 > audio::MAX_SAMPLES) sendQuestion();
    else if (millis() - heardAt > QUIET_END || millis() - freeAt > LONGEST) stopFree("Chat ended. Tap to chat again.");
    return;
  }
  std::string bad;
  { Hold h; bad = status.trouble; }
  if (!bad.empty() && !answering()) {           // shows what went wrong, and does not try forever
    handsFree = Free::Off;
    return;
  }
  if (answering() || audio::sounding() || audio::state(c, l) == audio::State::Playing) { quietFrom = heardAt = millis(); return; }
  if (millis() - quietFrom < 150) return;
  newTurn();
  spoke = false;
  audio::startRecording(true);
  listening = true;
}

// ---- Drawing on both cores ------------------------------------------------------------------
// The loop hands every second strip to a helper on the other core. That core may be busy with the
// network: a strip that the helper has not begun by then, the loop draws itself.
struct Strip { int y, x0, x1; uint16_t *to; };
static struct { Strip strip; std::atomic<int> state{0}; TaskHandle_t helper = nullptr, loop = nullptr; } share;
enum { Free_, Offered, Taken, Drawn };
static void draw(const Strip &s) { screen.strip(s.y, board::STRIP_ROWS, s.to, s.x0, s.x1); }
static void helper(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    int was = Offered;
    if (!share.state.compare_exchange_strong(was, Taken)) continue;
    draw(share.strip);
    share.state = Drawn;
    xTaskNotifyGive(share.loop);
  }
}
static void drawScreen() {
  static_assert(board::STRIP_ROWS == ui::Screen::ROWS, "strips");
  Strip todo[ui::H / board::STRIP_ROWS];
  int n = 0;
  for (int s = 0; s * board::STRIP_ROWS < ui::H; s++) {         // only what changed
    Strip &t = todo[n];
    t.y = s * board::STRIP_ROWS;
    if (screen.damage(s, t.x0, t.x1)) n++;
  }
  if (!share.helper) {
    share.loop = xTaskGetCurrentTaskHandle();
    xTaskCreatePinnedToCore(helper, "draw", 4096, nullptr, 2, &share.helper, 0);
  }
  for (int i = 0; i < n; i += 2) {
    const bool two = i + 1 < n && share.helper;
    if (two) {
      todo[i + 1].to = board::stripBuffer(1);
      share.strip = todo[i + 1];
      share.state = Offered;
      xTaskNotifyGive(share.helper);
    }
    todo[i].to = board::stripBuffer();
    draw(todo[i]);
    if (two) {
      int was = Offered;
      if (share.state.compare_exchange_strong(was, Taken)) draw(todo[i + 1]);
      else while (share.state != Drawn) ulTaskNotifyTake(pdTRUE, 2);
      share.state = Free_;
    }
    for (int k = i; k < i + 2 && k < n; k++) {
      if (k > i && !two) { todo[k].to = board::stripBuffer(); draw(todo[k]); }
      board::sendStrip(todo[k].y, todo[k].to, todo[k].x0, todo[k].x1);
    }
  }
}

// ---- Clock ---------------------------------------------------------------------------------
// The system clock runs in UTC, except when the user set it by hand: then it holds that very time.
static bool byHand() { return settings.clock == "hand"; }
static void useZone() { setenv("TZ", byHand() ? "UTC0" : settings.clock.c_str(), 1); tzset(); }
static void setClock(uint32_t t) {
  const timeval tv = {(time_t)t, 0};
  settimeofday(&tv, nullptr);
  Serial.printf("clock: set, chip %s\n", board::writeClock(t) ? "ok" : "MISSING");
}
static bool localNow(tm &c) {
  const time_t t = time(nullptr);
  localtime_r(&t, &c);
  return (uint32_t)t >= TIME_KNOWN;
}
static void runClock() {
  const uint32_t t = serverTime.exchange(0);
  if (!t || byHand()) return;
  const uint32_t real = t + (millis() - serverTimeAt) / 1000;
  const int32_t off = (int32_t)(real - (uint32_t)time(nullptr));
  if (off > 2 || off < -2) setClock(real);
}

// ---- History -------------------------------------------------------------------------------
// Writing to flash stops both cores for a moment, so it waits until nothing sounds or records.
static void saveTalk(bool now) {
  static const Diary::Flash flash = portal::diaryFlash();
  static uint32_t quietAt = 0;
  if (!now) {
    const bool gap = !listening && !audio::sounding() && (handsFree == Free::Off ? !answering() : handsFree == Free::Live && side == Side::Thinking);
    if (!gap) { quietAt = millis(); return; }
    if (handsFree == Free::Off && millis() - quietAt < 400) return;
  }
  Hold h;
  for (auto &s : talk.all) {
    if (s.saved) continue;
    if (s.waits) { if (now) continue; break; }  // keep them in order
    if (!talk.diary.write(flash, s)) Serial.println("history: could not save");
    s.saved = true;
    if (!now) break;                            // one for each frame
  }
}
static void loadTalk() {
  const std::vector<Diary::Entry> old = talk.diary.load(portal::diaryFlash());
  for (auto &e : old) { Said s; static_cast<Diary::Entry &>(s) = e; s.waits = false; s.saved = true; talk.all.push_back(s); }
  Serial.printf("history: %u entries\n", (unsigned)old.size());
}
static void clearTalk() {
  Hold h;
  if (dictation.id) dictation.id = 0;
  talk.all.clear();
  talk.version++;
  Serial.printf("history: cleared %s\n", talk.diary.clear(portal::diaryFlash()) ? "ok" : "FAILED");
}

static void showTalk(ui::Menu &m) {
  static std::vector<Said> copy;                // the texts that the screen points to
  static std::vector<ui::Menu::Talk> rows;
  static uint32_t version = 0, day = 0, laidOut = 0;
  tm now;
  localNow(now);
  Hold h;
  if (version != talk.version || day != (uint32_t)now.tm_yday) {
    version = talk.version; day = now.tm_yday;
    copy = talk.all;
    rows.clear();
    for (auto &s : copy) {
      std::string small = s.orb ? "Orb" : "You";
      if (s.at >= TIME_KNOWN) {
        tm c;
        const time_t t = s.at;
        localtime_r(&t, &c);
        char b[32];
        strftime(b, sizeof b, c.tm_yday == now.tm_yday && c.tm_year == now.tm_year ? ", %H:%M" : ", %d %b %H:%M", &c);
        small += b;
      }
      if (s.waits) { static const char dots[] = "..."; rows.push_back({dots, 3, small, true}); }
      else rows.push_back({s.text.data(), s.text.size(), small, !s.orb});
    }
    laidOut++;
  }
  m.version = laidOut;
  m.story = &rows;
}

// ---- Settings and history pages --------------------------------------------------------------
static void openPicker(bool story) {
  stopFree(nullptr);
  newTurn();
  notice.clear();
  if (story) picker.openStory(millis()); else picker.openMenu(millis());
}
static void closePicker() { picker.close(); listWanted = -1; }

static void pickNetwork(const std::string &name);
static void runPicker(bool touch, float x, float y) {
  Settings s = settings;                        // only this task changes them
  tm c;
  const Picker::Event e = picker.touch(touch, x, y, millis(), s);
  if (e == Picker::Clear) { clearTalk(); startOver(); }
  else if (e == Picker::Join) pickNetwork(picker.network());
  else if (e == Picker::Setup) {
    if (update::onTrial()) { closePicker(); flash("One moment: the new version is still being checked.", 4000); return; }
    Preferences p;
    p.begin("voiceorb", false);
    p.putString("wanted", picker.network().c_str());
    p.putBool("setup", true);
    p.end();
    saveTalk(true);
    ESP.restart();
  }
  else if (e == Picker::Look || e == Picker::Install) {
    updateWanted = e == Picker::Install ? InstallUpdate : LookForUpdate;
    xTaskNotifyGive(brainTask);
  }
  else if (e != Picker::Nothing) {
    const bool was = byHand(), zone = s.clock != settings.clock;
    const time_t t = time(nullptr);
    if (e == Picker::SetTime) localNow(c);      // today, in the zone so far
    { Hold h; settings = s; }
    if (e == Picker::SetTime || zone) useZone();
    if (e == Picker::SetTime) {
      const int year = c.tm_year + 1900;
      setClock(epochOf(year < 2025 ? 2025 : year, c.tm_mon + 1, c.tm_mday, picker.hour(), picker.minute(), 0));
    } else if (zone && was && (uint32_t)t >= TIME_KNOWN) {
      gmtime_r(&t, &c);                         // the hand-set time was local: put it back into UTC
      c.tm_isdst = -1;
      setClock(mktime(&c));
      checkWanted = true;                       // and let the server correct it
      xTaskNotifyGive(brainTask);
    }
    if (!portal::store(s)) flash("Could not save the choice", 3000);
  }
  if (picker.wantsDial()) {
    const bool known = localNow(c);
    picker.openDial(known ? c.tm_hour : 12, known ? c.tm_min : 0);
  }
  if (millis() - picker.lastTouch() > (picker.page() == Picker::Story || picker.page() == Picker::Speed ? 180000 : 40000) && !picker.facts.busy) picker.close();
  const int kind = picker.list() < Picker::MODELS ? picker.list() : -1;
  if (kind != listWanted) {
    { Hold h; tested.word.clear(); }
    listWanted = kind;
    if (kind >= 0) xTaskNotifyGive(brainTask);
  }
}

static void handleTouch() {
  static bool down = false, swiping = false, waiting = false, woke = false;
  static float x0, y0, v0, x, y;
  static uint32_t since = 0;
  static int misses = 0;
  float nx, ny;
  bool touch = !dark && board::readTouch(nx, ny);   // so a pocket can't start a recording
  if (touch) { x = nx; y = ny; misses = 0; }
  else if (down && ++misses < 3) touch = true;  // ride over a missed read
  if (!touch && !board::hasTouch()) return;
  if (touch) lastActive = millis();
  static bool leaving = false;                  // the finger that opened or closed the menu is still down
  if (leaving) { if (touch) return; leaving = false; }
  if (picker.isOpen()) {
    down = false;
    runPicker(touch, x, y);
    leaving = !picker.isOpen() && touch;
    return;
  }

  if (touch && !down) {
    down = true; swiping = false; since = millis(); woke = screenOff;
    x0 = x; y0 = y; v0 = volume;
    std::string c; float l;
    // While it talks, wait a moment to see if this is a tap or a swipe.
    waiting = handsFree != Free::Off || answering() || audio::state(c, l) == audio::State::Playing;
    if (!waiting) startListening();
  } else if (touch) {
    const float dy = y0 - y, dx = fabsf(x - x0);
    if (!swiping && fabsf(dy) > 45 && fabsf(dy) > 2 * dx && millis() - since < 700) {
      swiping = true;
      if (listening && handsFree == Free::Off) { size_t n; listening = false; audio::stopRecording(n); }
      waiting = false;
    }
    if (!swiping && fabsf(dx) > 60 && fabsf(dx) > 2 * fabsf(dy) && millis() - since < 700) {
      if (listening) { size_t n; listening = false; audio::stopRecording(n); }
      down = waiting = false;
      leaving = true;
      openPicker(x > x0);
      return;
    }
    if (swiping) {
      volume = constrain((int)(v0 + dy / 3), 0, 100);
      audio::setVolume(volume);
      volumeUntil = millis() + 1200;
    } else if (waiting && millis() - since > 300) {
      waiting = false;
      stopFree(nullptr);                        // holding always asks one question
      startListening();
    } else if (listening && handsFree == Free::Off && audio::recorded() + 400 > audio::MAX_SAMPLES) sendQuestion();
  } else if (down) {
    down = false;
    if (swiping) {
      Preferences p;
      p.begin("voiceorb", false);
      p.putInt("volume", volume);
      p.end();
      audio::tick();                            // lets you hear the new volume
      if (!volume) flash("Sound is off. Swipe up to turn it on.", 3000);
    } else if (waiting) {
      std::string c; float l;
      const bool playing = audio::state(c, l) == audio::State::Playing;
      if (handsFree != Free::Off && !playing && !answering()) stopFree("Chat ended");
      else { cutAt = audio::playedMs(); newTurn(); }            // a tap stops the answer
    }
    else if (listening) {
      if (millis() - since < 350) {
        size_t n;
        listening = false;
        audio::stopRecording(n);
        if (!woke) startFree();                 // the first tap on a dark screen only wakes it
      } else sendQuestion();
    }
  }
}

static void handleButton() {
  static bool down = false, done = false;
  static uint32_t since = 0;
  const bool b = board::bootPressed();
  if (b && !down) { down = true; done = false; since = millis(); }
  else if (b && !done && millis() - since > 2000) {
    done = true;
    Preferences p;
    p.begin("voiceorb", false);
    if (!setupMode) saveTalk(true);
    p.putBool("setup", !setupMode);             // hold again to leave setup
    p.end();
    ESP.restart();
  } else if (!b && down && millis() - since > 40) {
    down = false;
    if (done || setupMode) return;
    lastActive = millis();
    if (dark) { dark = false; return; }         // the first press only wakes the screen
    if (picker.isOpen()) { closePicker(); return; }
    stopFree(nullptr);
    listening = false;
    newTurn();
    startOver();
    flash("New conversation", 2000);
  }
}

static void handlePower() {
  static uint32_t checkedAt = 0;
  if (millis() - checkedAt < 60) return;
  checkedAt = millis();
  if (!board::powerClicked() || setupMode) return;
  const bool asleep = !dark && screenOff;
  dark = !dark && !asleep;                      // also wakes a screen that went off by itself
  lastActive = millis();
  if (dark) closePicker();
  if (dark) stopFree(nullptr);                  // no way to stop it otherwise, and it costs money
  if (dark && listening) {                      // drop a half-finished question
    size_t n;
    listening = false;
    audio::stopRecording(n);
  }
  Serial.printf("screen %s\n", dark ? "off" : "on");
}

// Joins the main network, or else whichever other known one is in reach.
static std::vector<Net> known, order;
static std::string joining;
static uint8_t lastPoint[6];
static int lastChannel = 0;

// Asking the router for an address takes a second or more. After a sleep the last one is still ours
// for a good while, so use it again until half of its time is over, as the router would expect.
static struct { IPAddress ip, gate, mask, dns; uint32_t at = 0, seconds = 0; } lease;
static bool leaseGood() { return lease.at && (millis() - lease.at) / 1000 < lease.seconds / 2; }
static void askForAddress() {
  if (!borrowed) return;
  borrowed = false;
  WiFi.config(IPAddress(), IPAddress(), IPAddress());
}
static void noteLease() {
  if (borrowed) return;
  lease.at = 0;
  esp_netif_t *e = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  struct netif *n = e ? (struct netif *)esp_netif_get_netif_impl(e) : nullptr;
  const struct dhcp *d = n ? netif_dhcp_data(n) : nullptr;
#ifdef NAP_TEST                                 // the emulator has no router: pretend one gave 100 s
  lease.seconds = 100;
#else
  if (!d || !d->offered_t0_lease) return;
  lease.seconds = d->offered_t0_lease < 86400 ? d->offered_t0_lease : 86400;
#endif
  lease.ip = WiFi.localIP(); lease.gate = WiFi.gatewayIP(); lease.mask = WiFi.subnetMask(); lease.dns = WiFi.dnsIP();
  lease.at = millis() | 1;
  Serial.printf("wifi: address for %lu s\n", (unsigned long)lease.seconds);
}

static void join(const Net &n) {
  askForAddress();
  joining = n.ssid;
  joinedAt = 0;
  Serial.printf("wifi: trying %s\n", n.ssid.c_str());
  WiFi.begin(n.ssid.c_str(), n.pass.empty() ? nullptr : n.pass.c_str());
}

// ---- Sleep ---------------------------------------------------------------------------------
// With the screen off the panel and the sound chip rest. On battery the Wi-Fi goes off too, and
// the chip sleeps, looking four times a second whether PWR was pressed or a charger came.
static bool resting = false, radioOff = false, quickJoin = false;
static uint32_t restingAt = 0;
static void radioOn() {
  if (!radioOff) return;
  radioOff = false;
  rejoinAt = millis() | 1;
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  quickJoin = false;
  for (auto &n : known) if (n.ssid == joining && lastChannel) {         // the same access point as before: no search
    quickJoin = true;
    if (leaseGood()) borrowed = WiFi.config(lease.ip, lease.gate, lease.mask, lease.dns); else askForAddress();
    WiFi.begin(n.ssid.c_str(), n.pass.empty() ? nullptr : n.pass.c_str(), lastChannel, lastPoint);
  }
  if (!quickJoin) join(known[0]);
}
static void wakeUp() {
  if (!resting) return;
  const uint32_t t0 = millis();
  resting = false;
  radioOn();
  board::panelWake();
  screen.redraw();
  audio::rest(false);
  Serial.printf("sleep: awake after %lu s, in %lu ms\n", (unsigned long)((t0 - restingAt) / 1000), (unsigned long)(millis() - t0));
}
static void sleepOn(bool battery) {             // called over and over while the screen is off
  const bool quiet = handsFree == Free::Off && !listening && !answering() && !audio::sounding() && !brainBusy && !voiceBusy;
  if (!resting) {
    if (!quiet) { delay(30); return; }
    saveTalk(true);
    board::panelSleep();
    audio::rest(true);
    resting = true;
    restingAt = millis();
    Serial.println("sleep: screen and sound");
  }
  if (!battery) {                               // a cable is in: stay reachable
    restingAt = millis();
    if (radioOff) {
      radioOn();
#if ARDUINO_USB_CDC_ON_BOOT
      Serial.end();                             // the computer should see the port anew
      Serial.begin(115200);
      Serial.setTxTimeoutMs(0);
#endif
    }
    delay(30);
    return;
  }
  if (!radioOff) {
    if (!quiet) { delay(30); return; }
    lastChannel = 0;
    if (WiFi.status() == WL_CONNECTED && WiFi.BSSID()) { memcpy(lastPoint, WiFi.BSSID(), 6); lastChannel = WiFi.channel(); }
    WiFi.scanDelete();
    WiFi.disconnect();
    WiFi.mode(WIFI_OFF);
    radioOff = brainDrop = voiceDrop = true;
    Serial.println("sleep: Wi-Fi and chip");
  }
  if (millis() - restingAt > POWER_OFF_AFTER) {
    Serial.println("sleep: switching off");
    saveTalk(true);
    board::powerOff();
    restingAt = millis();                       // still here: go on sleeping
  }
  if (board::bootPressed()) delay(10); else board::nap(250, !dark);
}

struct Seen { std::string name; int signal; bool open; };
static std::vector<Seen> seen;                  // the networks in reach, as of the last look
static bool scanning = false;
static uint32_t scanAt = 0, pickedAt = 0;
static void startScan() { WiFi.scanDelete(); WiFi.scanNetworks(true); scanning = true; scanAt = millis(); }
static void listKnown() {
  known = unpackNets(settings.nets);
  known.insert(known.begin(), Net{settings.ssid, settings.pass});
}

// Tapped in the list. It is tried at once, and first from then on. The other known ones still step in
// when it is out of reach.
static void pickNetwork(const std::string &name) {
  Settings s = settings;
  bool have = name.empty();
  for (auto &n : known) have |= n.ssid == name;
  if (!have) addNet(s.ssid, s.pass, s.nets, name, "");          // an open one
  s.wifi = name;
  { Hold h; settings = s; }
  if (!portal::store(s)) flash("Could not save the choice", 3000);
  listKnown();
  const bool on = WiFi.status() == WL_CONNECTED;
  if (name.empty() ? on : on && name == WiFi.SSID().c_str()) return;
  if (scanning) { esp_wifi_scan_stop(); WiFi.scanDelete(); scanning = false; }
  order.clear();
  quickJoin = false;
  noInternet = false;
  wifiSays(name, WifiFail::None);
  WiFi.disconnect();
  brainDrop = voiceDrop = true;
  if (name.empty()) { joining.clear(); return; }                // looks which one is strongest
  for (auto &n : known) if (n.ssid == name) { join(n); break; }
  pickedAt = millis() | 1;
}

static const char *strength(int dbm) { return dbm > -60 ? "strong" : dbm > -75 ? "fair" : "weak"; }
static void showNetworks() {
  auto &f = picker.facts;
  const bool on = WiFi.status() == WL_CONNECTED;
  const std::string here = on ? WiFi.SSID().c_str() : "";
  f.wifi = on ? here + (noInternet ? ", no internet" : "") : joining.empty() ? "Looking for networks" : failOf(joining) == WifiFail::None ? "Joining " + joining : "Not connected";
  if (picker.page() != Picker::Networks || picker.held()) return;         // rows do not move under a finger
  f.wifiFoot = scanning ? "Looking for networks..." : "Only 2.4 GHz networks show up";
  auto &l = f.networks;
  l.clear();
  l.push_back({"Automatic", "The strongest one it knows", settings.wifi.empty(), false});
  auto add = [&](const std::string &name, const Seen *s) {
    for (auto &x : l) if (&x != &l[0] && x.name == name) return;
    bool mine = false;
    for (auto &n : known) mine |= n.ssid == name;
    const WifiFail bad = failOf(name);
    const std::string how = s ? strength(s->signal) : "";
    std::string about;
    if (on && name == here) about = noInternet ? "Joined, but no internet" : std::string("Connected, ") + strength(WiFi.RSSI());
    else if (!on && name == joining && bad == WifiFail::None) about = "Joining...";
    else if (mine && bad != WifiFail::None && (s || bad != WifiFail::Away)) about = bad == WifiFail::Away ? "Saved, " + how : wifiShort(bad);
    else if (mine) about = s ? "Saved, " + how : "Saved, not in reach";
    else about = (s && s->open ? "No password, " : "Needs its password, ") + how;
    l.push_back({name, about, settings.wifi == name, mine ? bad == WifiFail::Password : !(s && s->open)});
  };
  auto find = [&](const std::string &name) { const Seen *b = nullptr; for (auto &s : seen) if (s.name == name && (!b || s.signal > b->signal)) b = &s; return b; };
  if (on) add(here, find(here));
  for (int pass = 0; pass < 2; pass++)          // those it knows, then the others, the strongest first as the scan sorts them
    for (auto &s : seen) { bool mine = false; for (auto &n : known) mine |= n.ssid == s.name; if (mine == !pass && l.size() < 16) add(s.name, find(s.name)); }
  for (auto &n : known) add(n.ssid, find(n.ssid));
}

static void keepOnline() {
  if (radioOff) return;
  static uint32_t since = millis(), askAgain = 0;
  if (borrowed && WiFi.status() == WL_CONNECTED && (badAddress || (!leaseGood() && handsFree == Free::Off && !brainBusy && !voiceBusy))) {
    Serial.println("wifi: asking for an address");
    lease.at = 0;
    askForAddress();
    askAgain = millis() | 1;
  }
  badAddress = false;
  if (askAgain && millis() - askAgain > 3000) { askAgain = 0; noteLease(); checkWanted = true; xTaskNotifyGive(brainTask); }
  if (quickJoin) {
    if (WiFi.status() == WL_CONNECTED) quickJoin = false;
    else if (millis() - rejoinAt > 5000) {      // it is not there any more: search as usual
      quickJoin = false;
      WiFi.disconnect();
      askForAddress();
      if (known.size() < 2) join(known[0]); else since = millis() - 9000;
    }
    else since = millis();
    if (quickJoin) return;
  }
  const bool page = picker.page() == Picker::Networks, on = WiFi.status() == WL_CONNECTED;
  if (pickedAt) { since = pickedAt; pickedAt = 0; }
  if (scanning) {
    const int n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING && millis() - scanAt < 15000) { if (on) since = millis(); return; }
    if (n >= 0) {
      seen.clear();
      for (int i = 0; i < n; i++) if (WiFi.SSID(i).length()) seen.push_back({WiFi.SSID(i).c_str(), (int)WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN});
      Serial.printf("wifi: %d in sight\n", n);
    }
    WiFi.scanDelete();
    scanning = false;
    scanAt = millis();
    if (on) { since = millis(); return; }
    std::vector<std::pair<std::string, int>> sight;
    for (auto &s : seen) sight.push_back({s.name, s.signal});
    order = bestFirst(known, sight);
    preferNet(order, settings.wifi);
  } else if (on) {
    since = millis();
    order.clear();
    static uint32_t askedAt = 0;
    if (noInternet && !brainBusy && millis() - askedAt > 15000) { askedAt = millis(); checkWanted = true; xTaskNotifyGive(brainTask); }     // perhaps it has by now
    if (page && (!scanAt || millis() - scanAt > 12000)) startScan();       // keeps the list fresh while somebody looks
    return;
  } else {
    // Give it 9 seconds, or less once it has said no.
    const uint32_t tried = millis() - since;
    if (!joining.empty() && tried < 9000 && !(failOf(joining) != WifiFail::None && tried > 4000)) return;
    if (!joining.empty() && failOf(joining) == WifiFail::None) {
      bool near = false;
      for (auto &s : seen) near |= s.name == joining;
      wifiSays(joining, joinedAt ? WifiFail::NoAddress : near ? WifiFail::Refused : WifiFail::Away);
    }
    if (order.empty()) {
      WiFi.disconnect();
      startScan();
      since = millis();
      return;
    }
  }
  WiFi.disconnect();
  join(order.front());
  order.erase(order.begin());
  since = millis();
}

static void describe(ui::View &v) {
  std::string caption;
  float level = 0;
  const audio::State sound = audio::state(caption, level);
  std::string heard, bad;
  std::string problem;                          // why the live connection was no use
  bool busy;
  {
    Hold h;
    heard = status.heard; bad = status.trouble; busy = status.busy;
    if (!freeText.bye.empty() && handsFree == Free::Off) { flash(freeText.bye.c_str(), 5000); freeText.bye.clear(); }
    if (handsFree == Free::Steps && !freeText.problem.empty()) {
      if (millis() - freeText.problemAt < 7000) problem = freeText.problem;
      else v.note = "Standard speed";
    }
  }
  const Free mode = handsFree;
  const Side at = side;
  static uint32_t endedAt = 0;
  const bool playing = sound == audio::State::Playing;
  if (listening || busy || playing || mode != Free::Off) { lastActive = millis(); endedAt = millis(); }

  const bool open = mode == Free::Steps && listening, live = mode == Free::Live;
  if (open || (live && !playing && (at == Side::Waiting || at == Side::Talking))) {
    const bool talks = live ? at == Side::Talking : audio::ear() != audio::Ear::Waiting;
    v.mode = talks ? ui::Mode::Listening : ui::Mode::Waiting;
    v.level = audio::micLevel();
    v.caption = !problem.empty() ? problem : !bad.empty() ? bad : talks ? "Listening" : "Go ahead, I'm listening";
    v.note += v.note.empty() ? "Tap to end" : "\nTap to end";
  }
  else if (listening) { v.mode = ui::Mode::Listening; v.level = audio::micLevel(); v.caption = "Listening"; }
  else if (playing) {
    v.mode = ui::Mode::Speaking; v.level = level; v.caption = caption;
    if (mode != Free::Off) v.note = "Tap to stop the answer";
  }
  else if (live) { v.mode = ui::Mode::Thinking; v.caption = at == Side::Connecting ? "Connecting" : heard.empty() ? "Thinking" : heard; }
  else if (!bad.empty()) { v.mode = ui::Mode::Trouble; v.caption = bad; }
  else if (busy) { v.mode = ui::Mode::Thinking; v.caption = heard; }
  else if (!soundOk) { v.mode = ui::Mode::Trouble; v.caption = "The audio chip did not answer. Restart the board."; }
  else if ((int32_t)(noticeUntil - millis()) > 0) v.caption = notice;
  else if (WiFi.status() != WL_CONNECTED) {
    v.mode = ui::Mode::Thinking;
    v.caption = joining.empty() ? "Looking for your Wi-Fi" : "Joining " + joining;
    std::vector<std::pair<std::string, WifiFail>> tried;
    for (auto &n : known) if (const WifiFail f = failOf(n.ssid); f != WifiFail::None) tried.push_back({n.ssid, f});
    if (tried.size() == known.size()) { v.mode = ui::Mode::Trouble; v.caption = wifiProblem(tried); }   // every one was tried
    v.note = "Tap to choose a network";
  } else if (noInternet) {
    v.mode = ui::Mode::Trouble;
    v.caption = std::string("Joined \"") + WiFi.SSID().c_str() + "\", but it has no internet. It may want you to log in.";
    v.note = "Swipe left to choose another";
  } else if (!caption.empty() && millis() - endedAt < 6000) v.caption = caption;   // leave the last line up
  else v.caption = IDLE;
  if ((int32_t)(volumeUntil - millis()) > 0) v.volume = volume;
}

// ---- Updates and the Speed page -----------------------------------------------------------------
static void showFacts(const Charge &power) {
  const update::Info u = update::info();
  auto &f = picker.facts;
  const std::string mine = ORB_NAME, next = u.name;
  const bool strong = !power.ok || power.usb || power.percent >= 30;
  f.ready = f.installs = f.busy = false;
  f.progress = -1;
  f.now = mine; f.big = mine; f.small.clear(); f.button = "Check again";
  switch (u.state) {
    case update::State::Unknown: case update::State::Checking: f.small = "Looking for a newer one..."; f.button.clear(); break;
    case update::State::None: f.now += ", the newest"; f.small = "This is the newest version."; break;
    case update::State::Failed: f.small = u.trouble; break;
    case update::State::Ready:
      f.ready = !u.failedBefore; f.installs = true;
      f.now = next + " is ready"; f.big = f.now;
      f.small = u.about + "\n" + (u.failedBefore ? "It did not work last time, so " + mine + " came back." : !strong ? "Plug it in, or charge it to 30% first."
                                                   : "Takes about a minute. Your settings and history stay.");
      f.button = strong ? "Update now" : "";
      break;
    case update::State::Loading:
      f.busy = true; f.progress = u.progress; f.button.clear();
      f.big = "Getting " + next + ", " + std::to_string((int)(u.progress * 100)) + "%";
      f.small = "If this stops halfway, your version just stays as it is.";
      break;
    case update::State::Restarting: f.busy = true; f.progress = 1; f.button.clear(); f.big = "Restarting"; f.small = "The new version starts in a moment."; break;
  }
  if (picker.page() != Picker::Speed) return;
  using namespace perf;
  auto &s = f.speed;
  s.clear();
  char b[48];
  auto row = [&](const char *name, const std::string &v) { s.push_back({name, v}); };
  auto ms = [](uint32_t v) { return v ? seconds(v) : std::string("-"); };
  snprintf(b, sizeof b, "%.0f / %.0f fps", fpsBusy, fpsCalm); row("Moving, calm", b);
  snprintf(b, sizeof b, "%.1f ms", drawMs); row("Drawing a frame", b);
  row("Hands-free answer", shown(liveReply));
  row("Hold to talk answer", shown(holdReply));
  row("- hearing", shown(hearing));
  row("- thinking", shown(thinking));
  row("- voice", shown(speaking));
  row("Live line opens", ms(liveMs));
  row("Secure connection", ms(connectMs));
  row("Wi-Fi after sleep", shown(perf::joining));
  if (WiFi.status() == WL_CONNECTED) { snprintf(b, sizeof b, "%d dBm", (int)WiFi.RSSI()); row("Wi-Fi signal", b); }
  auto rate = [&](const char *name, bool asleep) {
    const float r = drain.perHour(asleep);
    if (r >= 0) snprintf(b, sizeof b, "%.1f%% an hour", r); else snprintf(b, sizeof b, "%lu min so far", (unsigned long)drain.minutes(asleep));
    row(name, b);
  };
  rate("Battery, awake", false);
  rate("Battery, asleep", true);
  snprintf(b, sizeof b, "%s, %u KB free", ORB_NAME, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024)); row("Version", b);
}

// A new version must show within a few minutes that the screen and touch work, and that it can
// reach the updates, so that there is always a way to the next one.
static void runUpdates(bool online, uint32_t frames) {
  static uint32_t lookAt = millis() + 25000, triedAt = 0;
  const bool quiet = handsFree == Free::Off && !listening && !brainBusy && !voiceBusy && !answering();
  if (update::onTrial()) {
    if (updatesWork && frames > 100 && board::hasTouch()) update::prove();
    else if (online && quiet && !updatesWork && millis() - triedAt > 15000) { triedAt = millis(); updateWanted = LookForUpdate; xTaskNotifyGive(brainTask); }
  } else if (online && quiet && (int32_t)(millis() - lookAt) > 0) {         // once a day
    lookAt = millis() + 24 * 3600 * 1000UL;
    if (update::info().state != update::State::Ready) { updateWanted = LookForUpdate; xTaskNotifyGive(brainTask); }
  }
  const std::string news = update::news();
  if (!news.empty()) flash(news.c_str(), 10000);
}

void setup() {
  useExternalMemoryForTls();
  Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT
  Serial.setTxTimeoutMs(0);                     // never wait for a computer that is not listening
#endif
  shared = xSemaphoreCreateMutex();
  update::begin();
  const bool display = board::begin();
  uint32_t *lut = (uint32_t *)ps_malloc(ui::Screen::LUT_BYTES);
  if (!lut || !display) {
    for (;;) {
      Serial.println(lut ? "Display bus failed to start" : "PSRAM not found: choose PSRAM \"OPI PSRAM\" and upload again");
      delay(2000);
    }
  }
  screen.begin(lut);
  soundOk = audio::begin();

  Preferences p;
  p.begin("voiceorb", false);
  volume = p.getInt("volume", volume);
  setupMode = p.getBool("setup", false);
  if (setupMode) p.putBool("setup", false);
  p.end();
  audio::setVolume(volume);
  setupMode = !portal::load(settings) || setupMode;
  if (soundOk) audio::start();
  Serial.printf("Voice Orb: %s, touch %s, sound %s, %s, free %u internal %u external\n",
                board::revision() == board::Revision::V1_SH8601 ? "V1 (SH8601)"
                : board::revision() == board::Revision::V2_CO5300 ? "V2 (CO5300)" : "unknown revision",
                board::hasTouch() ? "ok" : "MISSING", soundOk ? "ok" : "FAILED", setupMode ? "setup" : "ready",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
  useZone();
  if (const uint32_t t = board::readClock()) { const timeval tv = {(time_t)t, 0}; settimeofday(&tv, nullptr); }
  Serial.printf("clock: %lu, %s\n", (unsigned long)time(nullptr), settings.clock.c_str());
  loadTalk();
  lastActive = millis();
  if (setupMode) { portal::begin(settings); return; }

  xTaskCreatePinnedToCore(brain, "brain", 12288, nullptr, 3, &brainTask, 0);
  xTaskCreatePinnedToCore(speaker, "voice", 12288, nullptr, 3, &voiceTask, 0);
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  listKnown();
#ifdef QEMU_TEST
  fakeWiFi.failed = [](const char *ssid, int reason) { wifiLost(ssid, reason); };
#else
  WiFi.onEvent([](arduino_event_id_t id, arduino_event_info_t i) {
    if (id == ARDUINO_EVENT_WIFI_STA_CONNECTED) joinedAt = millis() | 1;
    else if (id == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) wifiLost(std::string((const char *)i.wifi_sta_disconnected.ssid, i.wifi_sta_disconnected.ssid_len), i.wifi_sta_disconnected.reason);
  });
#endif
  if (known.size() < 2) join(known[0]);         // or else keepOnline() looks which one is strongest
}

void loop() {
  static uint32_t last = millis(), reportAt = 0, frames = 0, drawMs = 0;
  static float glow = 0;
  static Charge power;
  static uint32_t powerAt = 0;
  static TimeToFull toFull;
  static int minutesLeft = -1, warned = 100;
  static bool wasOnline = false;
  static uint32_t allFrames = 0, windowAt = 0, windowFrames = 0;
  static bool windowBusy = false;
  const uint32_t now = millis();
#ifdef BREAK_TEST                               // emulator only: versions that must be taken back
  if (BREAK_TEST == 1 && now > 6000) abort();
  if (BREAK_TEST == 2 && now > 6000) for (;;) {}
#endif

  handleButton();
  handlePower();
  if (setupMode) { portal::loop(); lastActive = now; }
  else {
    handleTouch();
    runSteps();
    runClock();
    saveTalk();
    keepOnline();
    const bool online = WiFi.status() == WL_CONNECTED;
    if (online && !wasOnline) {
      static uint32_t counted = 0;
      if (rejoinAt && counted != rejoinAt) { counted = rejoinAt; perf::joining.add(millis() - rejoinAt); Serial.printf("wifi: back in %lu ms%s\n", (unsigned long)(millis() - rejoinAt), borrowed ? ", same address" : ""); }
      noteLease();
      noInternet = false;
      wifiSays(WiFi.SSID().c_str(), WifiFail::None);
      {                                         // the next drop starts afresh, but a wrong password stays wrong
        Hold h;
        for (size_t i = fails.size(); i--;) if (fails[i].second != WifiFail::Password) fails.erase(fails.begin() + i);
      }
      Serial.printf("wifi: %s, signal %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
      static std::string before;
      if (before != WiFi.SSID().c_str()) {
        before = WiFi.SSID().c_str();
        moved = true;
        forgetClosed();
        picker.reset();
        Hold h;
        for (auto &t : tested.state) t.clear();
      }
      checkWanted = true;                       // tells the user early if the key is wrong
      xTaskNotifyGive(brainTask);
    }
    wasOnline = online;
    runUpdates(online, allFrames);
    // The radio naps between beacons to save power, which slows a conversation down.
    static bool awake = false;
    const bool wantAwake = millis() - lastActive < 20000;
    if (online && awake != wantAwake) { awake = wantAwake; WiFi.setSleep(!awake); }
  }
  if (!powerAt || now - powerAt > 3000) {
    powerAt = now;
    const Charge old = power;
    const auto was = power.state;
    power = board::readPower();
    minutesLeft = toFull.minutes(power, now);
    if (power.ok && power.battery) perf::drain.sample(!power.usb, power.percent, resting && radioOff, now);
    if (power.ok && old.ok && power.battery && !setupMode) {
      char b[48];
      if (power.usb && !old.usb) { snprintf(b, sizeof b, "Charging from %d%%", power.percent); flash(b, 4000); lastActive = millis(); }
      else if (!power.usb && old.usb) { snprintf(b, sizeof b, "On battery, %d%%", power.percent); flash(b, 4000); lastActive = millis(); }
      if (power.usb) warned = 100;
      else for (int low : {5, 15}) if (power.percent <= low && warned > low) {
        warned = low;
        snprintf(b, sizeof b, "Battery low, %d%%. Time to charge.", power.percent);
        flash(b, 8000);
        break;
      }
    }
    if (power.ok && power.state != was)
      Serial.printf("battery: %s, %d%%, %d mV\n", power.state == Charge::Charging ? "charging" : power.state == Charge::Full ? "full"
                    : power.state == Charge::Paused ? "not charging" : "in use", power.percent, power.millivolts);
  }

  ui::View v;
  if (setupMode) portal::show(v); else describe(v);
  const bool topped = power.usb && power.state == Charge::Full;
  if (power.ok && power.battery) { v.battery = topped ? 100 : power.percent; v.charging = power.state == Charge::Charging; v.full = topped; }
  if (!setupMode && power.ok && power.usb && v.mode == ui::Mode::Idle) {
    v.ring = power.battery;
    if (v.caption == IDLE) {
      char b[48];
      if (minutesLeft >= 60) snprintf(b, sizeof b, "Charging, about %d h %d min to full", minutesLeft / 60, minutesLeft % 60 / 5 * 5);
      else if (minutesLeft > 0) snprintf(b, sizeof b, "Charging, about %d min to full", minutesLeft);
      else snprintf(b, sizeof b, "Charging, %d.%02d V", power.millivolts / 1000, power.millivolts % 1000 / 10);
      v.note = !power.battery ? "No battery found" : topped ? "Fully charged" : v.charging ? b : "Plugged in, not charging";
    }
  }

  if (!setupMode && v.mode == ui::Mode::Idle && v.caption == IDLE && v.note.empty()) v.note = picker.facts.ready ? "Update ready\nSwipe left to see it" : "Swipe left: settings\nSwipe right: history";
  if (!setupMode) { showFacts(power); showNetworks(); }
  if (picker.facts.busy) lastActive = millis();
  tm c;
  if (!setupMode && localNow(c)) { char b[8]; strftime(b, sizeof b, "%H:%M", &c); v.time = b; }
  if (!setupMode) { Hold h; v.cost = usage.cost(); v.context = usage.context(); }
  if (picker.isOpen()) {
    std::string word;
    const int kind = picker.list();
    if (kind >= 0 && kind < Picker::MODELS) {
      Hold h;
      word = tested.word;
      for (size_t i = 0; i < tested.state[kind].size(); i++) if (tested.state[kind][i] != Untried) picker.mark(kind, i, tested.state[kind][i] == Answers);
    }
    v.mode = ui::Mode::Idle;
    v.volume = -1;
    picker.glide((now - last) / 1000.0f, screen.storyHeight(), settings);
    picker.view(settings, word, v.menu);
    if (picker.page() == Picker::Story) showTalk(v.menu);
  }

#ifdef QEMU_TEST
  static std::string said;
  std::string says = v.cost + ", " + v.context + ": " + v.caption;
  for (auto &r : v.menu.rows) says += " | " + r.name + ": " + r.small;
  if (says != said) { said = says; Serial.printf("[emu] %lu SCREEN %s\n", (unsigned long)now, says.c_str()); }
#endif
  // OLEDs wear where they are lit, so dim soon and switch off after a while.
  const uint32_t idle = millis() - lastActive;
  const bool off = dark || idle > (power.ok && !power.usb ? OFF_ON_BATTERY : OFF_ON_USB);
  if (!off) wakeUp();
  const float want = off ? 0 : idle > DIM_AFTER ? DIM : BRIGHT;
  if (glow != want) {
    glow += (want - glow) * (want > glow || dark ? .5f : .1f);
    if (fabsf(want - glow) < 2) glow = want;
    board::brightness((uint8_t)glow);
  }
  screenOff = off;
  if (off && glow == 0) {
    last = now;
    windowAt = 0;
    if (update::onTrial()) delay(30); else sleepOn(power.ok && !power.usb);
    return;
  }

  v.face = settings.look == "eye" ? ui::Face::Eye : settings.look == "pet" ? ui::Face::Pet : settings.look == "holo" ? ui::Face::Ghost : settings.look == "ape" ? ui::Face::Ape : ui::Face::Orb;
  screen.frame(v, (now - last) / 1000.0f);
  last = now;
  drawScreen();
  frames++; allFrames++; drawMs += millis() - now;
  if (now - reportAt > 10000) {
    Serial.printf("%.1f fps, %.1f ms a frame, free %u internal\n", frames * 1000.0f / (now - reportAt), (float)drawMs / frames,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    reportAt = now; frames = drawMs = 0;
  }
  // 50 frames a second while something happens, fewer to save power once it has been calm for a while.
  const bool busy = v.mode != ui::Mode::Idle || v.volume >= 0;
  const uint32_t pace = busy || picker.isOpen() || idle < 10000 ? 20 : idle < DIM_AFTER ? 33 : 50;
  if (!windowAt || windowBusy != busy || picker.isOpen()) { windowAt = millis(); windowFrames = 0; windowBusy = busy; }
  else if (++windowFrames, millis() - windowAt > 2000) {
    (busy ? perf::fpsBusy : perf::fpsCalm) = windowFrames * 1000.0f / (millis() - windowAt);
    if (busy) perf::drawMs = perf::drawMs ? perf::drawMs * .7f + (millis() - now) * .3f : millis() - now;
    windowAt = millis(); windowFrames = 0;
  }
  delay(millis() - now < pace ? pace - (millis() - now) : 1);
}
