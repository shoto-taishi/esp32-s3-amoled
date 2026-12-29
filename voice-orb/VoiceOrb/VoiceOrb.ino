// Voice Orb: talk to any OpenRouter model on the Waveshare ESP32-S3-Touch-AMOLED-1.8.
//
//   Tap               start a hands-free chat; tap again to end it
//   Tap while it talks   stop the answer
//   Hold the screen   ask one question, let go to send
//   Swipe up / down   volume
//   PWR               screen off or on; touch does nothing while it is off
//   BOOT              start a new conversation
//   Hold BOOT 2 s     setup page (Wi-Fi, OpenRouter key, models)
//
// Arduino IDE: board "ESP32S3 Dev Module", Flash 16MB, Partition "16M Flash
// (3MB APP/9.9MB FATFS)", PSRAM "OPI PSRAM", USB CDC On Boot "Enabled".

#include <Preferences.h>
#include <WiFi.h>
#include <atomic>
#include <deque>

#include "audio.h"
#include "board.h"
#include "live.h"
#include "net.h"
#include "openrouter.h"
#include "portal.h"
#include "speech.h"
#include "ui.h"

constexpr uint8_t BRIGHT = 210, DIM = 45;
constexpr uint32_t DIM_AFTER = 45 * 1000, OFF_ON_BATTERY = 3 * 60 * 1000, OFF_ON_USB = 10 * 60 * 1000;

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
static TaskHandle_t brainTask, voiceTask;

// Hands-free: the board listens, answers and listens again until the user taps. The live
// connection does all of that at once. Without it, the three usual requests take turns.
enum class Free { Off, Live, Steps };
static std::atomic<Free> handsFree{Free::Off};
enum class Side { Connecting, Waiting, Talking, Thinking };
static std::atomic<Side> side{Side::Connecting};    // what a live conversation is doing
static std::atomic<uint32_t> cutAt{0};              // how much of an answer was heard before a tap, in ms
static std::atomic<uint32_t> heardAt{0};            // when somebody last spoke, or it did
static struct { std::string problem, bye; uint32_t problemAt = 0; } freeText;           // under `shared`
constexpr uint32_t QUIET_END = 30 * 1000, LONGEST = 15 * 60 * 1000;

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
  if (settings.live == "off" || settings.live.empty()) return false;
  auto giveUp = [&](const std::string &why) {
    Serial.printf("live: %s\n", why.c_str());
    Hold h;
    freeText.problem = why;
    freeText.problemAt = millis();
    return false;
  };
  if (!refused.empty() && millis() - refusedAt < 10 * 60 * 1000) return giveUp(refused);

  bool bare = false;
  const uint32_t begun = millis();
  for (int failures = 0; failures < 3 && !ended();) {
    side = Side::Connecting;
    const uint32_t t0 = millis();
    http.warmUp();
    const int st = live.open(settings, history, http.handOver(), bare, ended);
    if (ended()) { live.close(); break; }
    if (st != 101) {
      const std::string why = live.whyRefused(st);
      if (st >= 400 && st < 500 && st != 429) { refused = why; refusedAt = millis(); return giveUp(why); }
      if (++failures > 1) return giveUp(why);
      continue;
    }
    Serial.printf("live: open in %lu ms\n", (unsigned long)(millis() - t0));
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
    auto keep = [&] {                           // remember it for the next connection
      if (words.empty()) return;
      history.add("user", heard.empty() ? "(spoken)" : heard);
      history.add("assistant", plain(words));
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
        for (int i = 0; i < 2 && sent; i++) {   // after connecting there may be some to catch up on
          have += audio::streamed(block + have, 960 - have);
          if (have < 960) break;
          sent = live.sound(block, 960);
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
          side = Side::Talking;
          break;
        case LiveEvent::SpeechEnd:
          heardAt = stoppedAt = millis();
          if (side == Side::Talking) side = Side::Thinking;
          break;
        case LiveEvent::Heard: {
          heard = e.text;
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

// ---- Listens to the question and thinks of the answer ------------------------------------
static void brain(void *) {
  static OpenRouterLink link;
  static Http http(link);
  static History history;
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    link.patience(100);
    if (handsFree == Free::Live) {
      if (forget.exchange(false)) history.clear();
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
        if (!checkKey(http, settings, e)) trouble(turn, e);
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
    std::string text, error;
    const uint32_t t0 = millis();
    bool ok = prepare((int16_t *)pcm, start, n);
    if (!ok && handsFree == Free::Off) error = "I didn't hear anything. Hold the screen while you talk.";
    ok = ok && transcribe(http, settings, pcm + start, n, stale, text, error);
    if (ok && text.empty()) { ok = false; error = handsFree == Free::Off ? "I didn't catch that." : ""; }
    const uint32_t t1 = millis();
    if (ok) {
      { Hold h; if (t == turn) status.heard = text; }
      history.add("user", text);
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
      ok = chat(http, settings, history, stale, [&](const std::string &d) { reply += d; cut.add(d); speakReady(false); }, error);
      if (ok) speakReady(true);
      if (hasHan(reply) && !isCantonese(reply) && reply.size() >= 60) cantonese = false;
      if (reply.empty()) history.dropLast(); else history.add("assistant", reply);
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
      if (ulTaskNotifyTake(pdTRUE, portMAX_DELAY) && WiFi.status() == WL_CONNECTED) http.warmUp();
      continue;
    }
    if (l.text.empty()) {
      audio::finish(l.turn);
      Hold h;
      if (l.turn == turn) status.busy = false;
      continue;
    }
    const Cancel stale = staleAfter(l.turn);
    std::string error;
    audio::mark(l.turn, l.text);
    const uint32_t t0 = millis();
    uint32_t first = 0;
    const bool ok = say(http, settings, l.text, stale, [&](const int16_t *p, size_t n) {
      if (!first) first = millis();
      return audio::play(l.turn, p, n, stale);
    }, error, l.cantonese);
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

static uint32_t freeAt = 0;
static void startFree() {
  if (WiFi.status() != WL_CONNECTED) { flash("Not on the Wi-Fi yet", 2500); return; }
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
    p.putBool("setup", !setupMode);             // hold again to leave setup
    p.end();
    ESP.restart();
  } else if (!b && down && millis() - since > 40) {
    down = false;
    if (done || setupMode) return;
    lastActive = millis();
    if (dark) { dark = false; return; }         // the first press only wakes the screen
    stopFree(nullptr);
    listening = false;
    newTurn();
    forget = true;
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
  if (dark) stopFree(nullptr);                  // no way to stop it otherwise, and it costs money
  if (dark && listening) {                      // drop a half-finished question
    size_t n;
    listening = false;
    audio::stopRecording(n);
  }
  Serial.printf("screen %s\n", dark ? "off" : "on");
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
    static uint32_t from = millis();
    v.mode = ui::Mode::Thinking;
    v.caption = "Joining " + settings.ssid;
    if (millis() - from > 25000) { v.mode = ui::Mode::Trouble; v.caption = "Can't join " + settings.ssid + ". Hold BOOT for 2 seconds to change it."; }
  } else if (!caption.empty() && millis() - endedAt < 6000) v.caption = caption;   // leave the last line up
  else v.caption = IDLE;
  if ((int32_t)(volumeUntil - millis()) > 0) v.volume = volume;
}

void setup() {
  useExternalMemoryForTls();
  Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT
  Serial.setTxTimeoutMs(0);                     // never wait for a computer that is not listening
#endif
  shared = xSemaphoreCreateMutex();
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
  if (soundOk) {
    // Until the speaker has been heard once, listen for the chime and show the result.
    const int tries = p.begin("voiceorb", false) ? p.getInt("spk", 0) : 0;
    const bool test = tries < 6 && !setupMode;
    if (test || volume) {
      const audio::Heard h = audio::chime(test);
      if (test) {
        char line[96];
        snprintf(line, sizeof line, h.ok ? "Speaker test passed (%d / %d)" : "Speaker test: the mic heard no chime (%d / %d)", h.with, h.without);
        flash(line, 15000);
        Serial.println(line);
        p.putInt("spk", h.ok ? 6 : tries + 1);
      }
    }
    p.end();
    audio::start();
  }
  Serial.printf("Voice Orb: %s, touch %s, sound %s, %s, free %u internal %u external\n",
                board::revision() == board::Revision::V1_SH8601 ? "V1 (SH8601)"
                : board::revision() == board::Revision::V2_CO5300 ? "V2 (CO5300)" : "unknown revision",
                board::hasTouch() ? "ok" : "MISSING", soundOk ? "ok" : "FAILED", setupMode ? "setup" : "ready",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
  lastActive = millis();
  if (setupMode) { portal::begin(settings); return; }

  xTaskCreatePinnedToCore(brain, "brain", 12288, nullptr, 3, &brainTask, 0);
  xTaskCreatePinnedToCore(speaker, "voice", 12288, nullptr, 3, &voiceTask, 0);
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(settings.ssid.c_str(), settings.pass.empty() ? nullptr : settings.pass.c_str());
}

void loop() {
  static uint32_t last = millis(), reportAt = 0, frames = 0, drawMs = 0;
  static float glow = 0;
  static Charge power;
  static uint32_t powerAt = 0;
  static TimeToFull toFull;
  static int minutesLeft = -1, warned = 100;
  static bool wasOnline = false;
  const uint32_t now = millis();

  handleButton();
  handlePower();
  if (setupMode) { portal::loop(); lastActive = now; }
  else {
    handleTouch();
    runSteps();
    const bool online = WiFi.status() == WL_CONNECTED;
    if (online && !wasOnline) {
      Serial.printf("wifi: %s, signal %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
      checkWanted = true;                       // tells the user early if the key is wrong
      xTaskNotifyGive(brainTask);
    }
    wasOnline = online;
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

  // OLEDs wear where they are lit, so dim soon and switch off after a while.
  const uint32_t idle = millis() - lastActive;
  const bool off = dark || idle > (power.ok && !power.usb ? OFF_ON_BATTERY : OFF_ON_USB);
  const float want = off ? 0 : idle > DIM_AFTER ? DIM : BRIGHT;
  if (glow != want) {
    glow += (want - glow) * (want > glow || dark ? .5f : .1f);
    if (fabsf(want - glow) < 2) glow = want;
    board::brightness((uint8_t)glow);
  }
  screenOff = off;
  if (off && glow == 0) { last = now; delay(30); return; }

  screen.frame(v, (now - last) / 1000.0f);
  last = now;
  for (int y = 0; y < ui::H; y += board::STRIP_ROWS) {
    uint16_t *b = board::stripBuffer();
    screen.strip(y, board::STRIP_ROWS, b);
    board::sendStrip(y, b);
  }
  frames++; drawMs += millis() - now;
  if (now - reportAt > 10000) {
    Serial.printf("%.1f fps, %.1f ms a frame, free %u internal\n", frames * 1000.0f / (now - reportAt), (float)drawMs / frames,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    reportAt = now; frames = drawMs = 0;
  }
  delay(millis() - now < 28 ? 28 - (millis() - now) : 1);
}
