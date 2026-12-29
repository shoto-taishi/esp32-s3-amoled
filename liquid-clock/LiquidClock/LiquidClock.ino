// Liquid Clock for the Waveshare ESP32-S3-Touch-AMOLED-1.8 (V1 and V2)
//
// The time stands in a tank of glowing liquid. Tilt the board and the liquid
// pours around the digits; when a minute passes the digits melt into the next
// ones and shove the liquid aside.
//
//   Tilt / shake   slosh                 Drag          push the liquid
//   Lie flat       weightless swirl      Double tap    next colour
//   Hold 1 s       set the time: drag the top half for hours, the bottom half
//                  for minutes, double tap for 12/24 h, hold again to save
//   BOOT button    next colour
//
// Arduino IDE: board "ESP32S3 Dev Module", Flash 16MB, PSRAM "OPI PSRAM",
// USB CDC On Boot "Enabled". No extra libraries are needed.

#include <Preferences.h>

#include "board.h"
#include "liquid.h"

// ---- Settings -------------------------------------------------------------
// If the liquid falls the wrong way on your board, change these.
constexpr bool SWAP_AXES = true;    // screen x follows the chip's y axis
constexpr float SIGN_X = -1, SIGN_Y = 1;

constexpr uint8_t BRIGHT = 210, DIM = 40;
constexpr uint32_t DIM_AFTER_MS = 60 * 1000;         // no movement or touch
constexpr uint32_t SLEEP_AFTER_MS = 5 * 60 * 1000;   // on battery: screen off until moved
// ---------------------------------------------------------------------------

static liquid::Clock sim;
static liquid::Renderer renderer;
static liquid::Frame *frames;       // three in PSRAM: one being drawn, one ready, one being written
static int readyFrame = -1, drawFrame = -1;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t renderTask;
static Preferences prefs;
static volatile uint32_t lastActive = 0, simSteps = 0, simMicros = 0;
static volatile bool onBattery = false;
static float restG[3] = {0, 0, 0};

static int writeSlot() {
  portENTER_CRITICAL(&lock);
  int i = 0;
  while (i == readyFrame || i == drawFrame) i++;
  portEXIT_CRITICAL(&lock);
  return i;
}

// Seconds since midnight when there is no working RTC.
static int softBase = 12 * 3600;
static uint32_t softStamp = 0;
static void now(int &h, int &m, int &s) {
  if (board::readClock(h, m, s)) return;
  const int t = (softBase + (millis() - softStamp) / 1000) % 86400;
  h = t / 3600; m = t / 60 % 60; s = t % 60;
}
static void setNow(int h, int m) {
  softBase = h * 3600 + m * 60;
  softStamp = millis();
  board::writeClock(h, m, 0);
}

static void readInput(liquid::Input &in) {
  static bool wasTouched = false;
  static int misses = 0;
  float x, y, z;
  if (board::readAccel(x, y, z)) {
    in.gx = SIGN_X * (SWAP_AXES ? y : x);
    in.gy = SIGN_Y * (SWAP_AXES ? x : y);
    const float v[3] = {x, y, z};
    float moved = 0;
    for (int i = 0; i < 3; i++) {
      moved += fabsf(v[i] - restG[i]);
      restG[i] += (v[i] - restG[i]) * .05f;
    }
    if (moved > .12f) lastActive = millis();
  }
  if (board::readTouch(x, y)) {
    in.touch = true; in.tx = x; in.ty = y;
    misses = 0;
  } else if (in.touch && ++misses >= 3) in.touch = false;   // ride over a missed read
  if (in.touch || wasTouched) lastActive = millis();
  wasTouched = in.touch;
}

// Core 0: sensors, clock and simulation at 60 steps a second.
static void simTask(void *) {
  liquid::Input in;
  uint32_t last = micros(), slowTick = 0;
  bool key = false;
  uint32_t keyAt = 0;
  for (;;) {
    const uint32_t t0 = micros();
    readInput(in);

    const bool k = board::bootPressed();
    if (k != key && millis() - keyAt > 40) {
      key = k; keyAt = millis();
      if (k) { sim.nextPalette(); lastActive = millis(); }
    }

    if (millis() - slowTick > 250) {
      slowTick = millis();
      int h, m, s;
      now(h, m, s);
      sim.setTime(h, m);
      static int divider = 0;
      if (divider++ % 40 == 0) {
        const board::Power p = board::readPower();
        onBattery = p.ok && !p.usb;
        sim.setLowBattery(onBattery && p.battery && p.percent <= 12);
      }
    }

    sim.step((t0 - last) * 1e-6f, in);
    last = t0;
    int h, m;
    if (sim.takeTimeSet(h, m)) setNow(h, m);
    if (sim.takePrefsChanged()) {
      prefs.putUChar("palette", sim.palette());
      prefs.putBool("h24", sim.use24h());
    }

    const int slot = writeSlot();
    sim.publish(frames[slot]);
    portENTER_CRITICAL(&lock);
    readyFrame = slot;
    portEXIT_CRITICAL(&lock);
    if (renderTask) xTaskNotifyGive(renderTask);

    const uint32_t spent = micros() - t0;
    simMicros = simMicros + spent; simSteps = simSteps + 1;
    const bool asleep = onBattery && millis() - lastActive > SLEEP_AFTER_MS;
    const uint32_t period = asleep ? 100000 : 16667;
    // Always give up at least a tick so the idle task can run.
    vTaskDelay(spent < period ? max<uint32_t>(1, pdMS_TO_TICKS((period - spent) / 1000)) : 1);
  }
}

void setup() {
  Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT
  Serial.setTxTimeoutMs(0);          // never wait for a computer that is not listening
#endif
  const bool display = board::begin();
  prefs.begin("liquid", false);

  int h = 12, m = 0, s = 0;
  if (!board::readClock(h, m, s)) {
    // First run: start from the moment this firmware was compiled.
    const char *t = __TIME__;
    h = (t[0] - '0') * 10 + t[1] - '0';
    m = (t[3] - '0') * 10 + t[4] - '0';
    setNow(h, m);
  }
  Serial.printf("Liquid Clock: %s, display %s, motion %s, rtc %s, free heap %u\n",
                board::revision() == board::Revision::V1_SH8601 ? "V1 (SH8601)"
                : board::revision() == board::Revision::V2_CO5300 ? "V2 (CO5300)" : "unknown revision",
                display ? "ok" : "FAILED", board::hasMotion() ? "ok" : "missing",
                board::hasRtc() ? "ok" : "missing", (unsigned)ESP.getFreeHeap());

  frames = (liquid::Frame *)ps_calloc(3, sizeof(liquid::Frame));
  int16_t *scratch = (int16_t *)ps_malloc(liquid::Clock::SCRATCH * sizeof(int16_t));
  if (!frames || !scratch || !display) {
    for (;;) {
      Serial.println(display ? "PSRAM not found: choose PSRAM \"OPI PSRAM\" and upload again" : "Display bus failed to start");
      delay(2000);
    }
  }
  renderer.begin();
  sim.begin(h, m, prefs.getBool("h24", true), prefs.getUChar("palette", 0), scratch);
  lastActive = millis();
  renderTask = xTaskGetCurrentTaskHandle();
  xTaskCreatePinnedToCore(simTask, "sim", 8192, nullptr, 2, nullptr, 0);
}

// Core 1: draw the newest frame.
void loop() {
  static float level = 0;
  static uint32_t frameCount = 0, reportAt = 0, drawMicros = 0;
  ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));

  const uint32_t idle = millis() - lastActive;
  const bool asleep = onBattery && idle > SLEEP_AFTER_MS;
  const float want = asleep ? 0 : idle > DIM_AFTER_MS ? DIM : BRIGHT;

  portENTER_CRITICAL(&lock);
  const bool fresh = readyFrame >= 0;
  if (fresh) { drawFrame = readyFrame; readyFrame = -1; }
  portEXIT_CRITICAL(&lock);

  if (fresh && !(asleep && level < 1)) {
    const uint32_t t0 = micros();
    for (int y = 0; y < liquid::SCREEN_H; y += board::STRIP_ROWS) {
      uint16_t *b = board::stripBuffer();
      if (!b) break;
      renderer.strip(frames[drawFrame], y, board::STRIP_ROWS, b);
      board::sendStrip(y, b);
    }
    drawMicros += micros() - t0;
    frameCount++;
  }
  if (fabsf(want - level) >= 1) {
    level += (want - level) * (want > level ? .2f : .05f);
    if (fabsf(want - level) < 1) level = want;
    board::brightness((uint8_t)level);
  }

  if (millis() - reportAt > 5000) {
    const float sec = (millis() - reportAt) / 1000.0f;
    const uint32_t steps = simSteps, us = simMicros;
    simSteps = 0; simMicros = 0;
    Serial.printf("%.1f fps, draw %.1f ms, sim %.1f steps/s at %.1f ms\n", frameCount / sec,
                  frameCount ? drawMicros / 1000.0f / frameCount : 0.0f, steps / sec, steps ? us / 1000.0f / steps : 0.0f);
    frameCount = 0; drawMicros = 0; reportAt = millis();
  }
}
