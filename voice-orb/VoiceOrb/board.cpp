#include "board.h"

#include "clock.h"

#include <Arduino.h>
#include <Wire.h>
#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_sleep.h>
#include <esp_heap_caps.h>

namespace board {

static constexpr int LCD_D0 = 4, LCD_D1 = 5, LCD_D2 = 6, LCD_D3 = 7, LCD_CLK = 11, LCD_CS = 12;
static constexpr int I2C_SDA = 15, I2C_SCL = 14, BOOT_KEY = 0, TOUCH_INT = 21, AMP = 46;
static constexpr int W = 368, H = 448;
static constexpr uint8_t EXPANDER = 0x20, AXP2101 = 0x34, ES8311 = 0x18;
static constexpr uint8_t TOUCH_V1 = 0x38, TOUCH_V2 = 0x15;

static Revision rev = Revision::Unknown;
static uint8_t touchAddr = 0;

// ---- I2C ------------------------------------------------------------------
static bool present(uint8_t a) {
  Wire.beginTransmission(a);
  return Wire.endTransmission() == 0;
}
static bool put(uint8_t a, uint8_t reg, uint8_t v) {
  Wire.beginTransmission(a);
  Wire.write(reg);
  Wire.write(v);
  return Wire.endTransmission() == 0;
}
static bool get(uint8_t a, uint8_t reg, uint8_t *d, size_t n) {
  Wire.beginTransmission(a);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(a, (uint8_t)n) != n) return false;
  for (size_t i = 0; i < n; i++) d[i] = Wire.read();
  return true;
}

static bool pmicGet(uint8_t r, uint8_t &v) { return get(AXP2101, r, &v, 1); }
static bool pmicPut(uint8_t r, uint8_t v) { return put(AXP2101, r, v); }
static Charger<bool (*)(uint8_t, uint8_t &), bool (*)(uint8_t, uint8_t)> charger(pmicGet, pmicPut);

// ---- Display ---------------------------------------------------------------
static spi_device_handle_t lcd = nullptr;
static constexpr int BUFFERS = 4;
static uint16_t *buffers[BUFFERS];
struct Job { spi_transaction_t col, row, px; };
static Job jobs[BUFFERS];
static int nextBuf = 0, inFlight = 0;

static void finishOne() {           // a strip is three queued transactions
  spi_transaction_t *t;
  for (int i = 0; i < 3; i++) spi_device_get_trans_result(lcd, &t, portMAX_DELAY);
  inFlight--;
}

static void command(uint8_t cmd, const uint8_t *data = nullptr, size_t n = 0) {
  if (!lcd) return;
  while (inFlight) finishOne();
  spi_transaction_t t = {};
  t.cmd = 0x02;                     // register write, one data line
  t.addr = (uint32_t)cmd << 8;
  t.flags = n ? SPI_TRANS_USE_TXDATA : 0;   // the driver refuses "data" of length 0
  for (size_t i = 0; i < n && i < 4; i++) t.tx_data[i] = data[i];
  t.length = n * 8;
  const esp_err_t e = spi_device_polling_transmit(lcd, &t);
  if (e != ESP_OK) Serial.printf("display command %02x failed: %s\n", cmd, esp_err_to_name(e));
}
static void command1(uint8_t cmd, uint8_t v) { command(cmd, &v, 1); }

static bool startBus() {
  spi_bus_config_t bus = {};
  bus.data0_io_num = LCD_D0;
  bus.data1_io_num = LCD_D1;
  bus.data2_io_num = LCD_D2;
  bus.data3_io_num = LCD_D3;
  bus.sclk_io_num = LCD_CLK;
  bus.data4_io_num = bus.data5_io_num = bus.data6_io_num = bus.data7_io_num = -1;
  bus.max_transfer_sz = W * STRIP_ROWS * 2;
  bus.flags = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_QUAD;
  if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;
  spi_device_interface_config_t dev = {};
  dev.command_bits = 8;
  dev.address_bits = 24;
  dev.mode = 0;
  dev.clock_speed_hz = 40 * 1000 * 1000;
  dev.spics_io_num = LCD_CS;
  dev.flags = SPI_DEVICE_HALFDUPLEX;
  dev.queue_size = BUFFERS * 3;
  if (spi_bus_add_device(SPI2_HOST, &dev, &lcd) != ESP_OK) { lcd = nullptr; return false; }
  for (auto &b : buffers) {
    b = (uint16_t *)heap_caps_aligned_alloc(16, W * STRIP_ROWS * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!b) return false;
  }
  return true;
}

static void startPanel(bool reset = true) {
  if (reset) {
    command(0x01);                  // software reset
    delay(200);
  }
  command(0x11);                    // sleep out
  delay(120);
  if (rev == Revision::V2_CO5300) {
    command1(0xFE, 0x00);
    command1(0xC4, 0x80);           // SPI mode
    command1(0x3A, 0x55);           // RGB565
    command1(0x53, 0x20);
    command1(0x63, 0xFF);
  } else {
    command(0x13);                  // normal mode
    command1(0x3A, 0x05);           // RGB565
    command1(0x53, 0x28);
  }
  command1(0x36, 0x00);             // RGB order, no rotation
  command(0x20);                    // inversion off
  command1(0x51, 0x00);             // stay dark until the first picture is in
  command1(0x58, 0x00);
  command(0x29);                    // display on
  delay(10);
}

uint16_t *stripBuffer(int ahead) {
  while (inFlight + ahead >= BUFFERS) finishOne();
  return buffers[(nextBuf + ahead) % BUFFERS];
}

void sendStrip(int y, uint16_t *pixels, int from, int to) {
  if (!lcd) return;
  Job &j = jobs[nextBuf];
  j = {};
  // V2's panel is wired 16 columns in.
  const int side = rev == Revision::V2_CO5300 ? 16 : 0, x0 = side + from, x1 = side + to - 1, y1 = y + STRIP_ROWS - 1;
  auto window = [](spi_transaction_t &t, uint8_t cmd, int a, int b) {
    t.cmd = 0x02;
    t.addr = (uint32_t)cmd << 8;
    t.flags = SPI_TRANS_USE_TXDATA;
    t.length = 32;
    t.tx_data[0] = a >> 8; t.tx_data[1] = a; t.tx_data[2] = b >> 8; t.tx_data[3] = b;
  };
  window(j.col, 0x2A, x0, x1);
  window(j.row, 0x2B, y, y1);
  j.px.cmd = 0x32;                  // memory write, pixels on four data lines
  j.px.addr = 0x2C00;
  j.px.flags = SPI_TRANS_MODE_QIO;
  j.px.length = (to - from) * STRIP_ROWS * 16;
  j.px.tx_buffer = pixels;
  ESP_ERROR_CHECK(spi_device_queue_trans(lcd, &j.col, portMAX_DELAY));
  ESP_ERROR_CHECK(spi_device_queue_trans(lcd, &j.row, portMAX_DELAY));
  ESP_ERROR_CHECK(spi_device_queue_trans(lcd, &j.px, portMAX_DELAY));
  inFlight++;
  nextBuf = (nextBuf + 1) % BUFFERS;
}

void brightness(uint8_t level) { command1(0x51, level); }

static uint32_t panelAt = 0;
void panelSleep() {
  command1(0x51, 0);
  command(0x28);                    // display off
  delay(5);
  command(0x10);                    // sleep in
  panelAt = millis();
}
void panelWake() {
  if (millis() - panelAt < 120) delay(120);     // it must not be woken sooner than that
  startPanel(false);                // repeats the settings, in case any were lost
}

// ---- Sleep -----------------------------------------------------------------------
bool nap(uint32_t ms, bool touchWakes) {
  const gpio_num_t boot = (gpio_num_t)BOOT_KEY, touch = (gpio_num_t)TOUCH_INT;
  while (inFlight) finishOne();
  Serial.flush();
  for (int p : {BOOT_KEY, TOUCH_INT, I2C_SDA, I2C_SCL, AMP}) gpio_sleep_sel_dis((gpio_num_t)p);     // keep them as they are
  touchWakes = touchWakes && digitalRead(TOUCH_INT) == HIGH;    // a line that rests low would never let it sleep
  gpio_wakeup_enable(boot, GPIO_INTR_LOW_LEVEL);
  if (touchWakes) gpio_wakeup_enable(touch, GPIO_INTR_LOW_LEVEL);
  esp_sleep_enable_gpio_wakeup();
  esp_sleep_enable_timer_wakeup(ms * 1000ULL);
  const esp_err_t e = esp_light_sleep_start();
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  gpio_wakeup_disable(boot);
  if (touchWakes) gpio_wakeup_disable(touch);
  if (e != ESP_OK) delay(20);
  return e == ESP_OK;
}

void powerOff() {
  uint8_t v = 0;
  if (!get(AXP2101, 0x10, &v, 1)) return;
  put(AXP2101, 0x10, v | 0x01);     // soft power-off, as in Waveshare's XPowersLib
  delay(1500);
}

// ---- Start-up ------------------------------------------------------------------
bool begin() {
  pinMode(BOOT_KEY, INPUT_PULLUP);
  pinMode(TOUCH_INT, INPUT_PULLUP);
  Wire.begin(I2C_SDA, I2C_SCL, 400000);
  Wire.setTimeOut(20);

  // The I/O expander holds the display and touch reset lines.
  if (present(EXPANDER)) {
    put(EXPANDER, 0x01, 0x00);
    put(EXPANDER, 0x03, 0xF8);      // pins 0..2 are outputs
    delay(20);
    put(EXPANDER, 0x01, 0x07);
    delay(120);
  }
  // Each revision has its own touch chip, so its address tells the two apart.
  for (int i = 0; i < 20 && !touchAddr; i++) {
    if (present(TOUCH_V1)) { touchAddr = TOUCH_V1; rev = Revision::V1_SH8601; }
    else if (present(TOUCH_V2)) { touchAddr = TOUCH_V2; rev = Revision::V2_CO5300; }
    else delay(10);
  }
  if (touchAddr == TOUCH_V1) put(TOUCH_V1, 0xA5, 0x01);   // monitor mode, as in Waveshare's demo
  if (touchAddr == TOUCH_V2) put(TOUCH_V2, 0xFE, 0x01);   // do not fall asleep

  // Its ALDO1 output feeds the audio parts. Do not count on it being on already.
  uint8_t rails = 0, volts = 0;
  if (get(AXP2101, 0x90, &rails, 1) && get(AXP2101, 0x92, &volts, 1)) {
    put(AXP2101, 0x92, (volts & 0xE0) | 28);        // 0.5 V + 28 x 0.1 V = 3.3 V
    put(AXP2101, 0x90, rails | 0x01);
    Serial.printf("audio power: was %s at %d mV, now on at 3300 mV\n", rails & 1 ? "on" : "OFF", 500 + (volts & 0x1F) * 100);
    delay(30);
  } else Serial.println("audio power: the power chip did not answer");

  charger.begin();

  // The power chip notes short presses of PWR once asked to. Holding it still cuts the power.
  uint8_t en = 0;
  if (get(AXP2101, 0x41, &en, 1)) put(AXP2101, 0x41, en | 0x08);
  put(AXP2101, 0x49, 0xFF);         // forget the press that switched the board on

  if (!startBus()) return false;
  startPanel();
  return true;
}

Revision revision() { return rev; }

// ---- Sensors --------------------------------------------------------------------
bool readTouch(float &x, float &y) {
  uint8_t d[5];                     // both chips use the same register layout
  if (!touchAddr || !get(touchAddr, 0x02, d, 5)) return false;
  const int n = d[0] & 0x0F;
  if (n == 0 || n > 5) return false;
  const int tx = (d[1] & 0x0F) << 8 | d[2], ty = (d[3] & 0x0F) << 8 | d[4];
  if (tx >= W + 20 || ty >= H + 20) return false;
  x = min(tx, W - 1); y = min(ty, H - 1);
  return true;
}

Charge readPower() { return charger.read(); }

// The PCF85063 keeps time while the board is off, for as long as the battery lasts.
static constexpr uint8_t CLOCK = 0x51;
uint32_t readClock() {
  uint8_t r[8];
  return get(CLOCK, 0x03, r, 8) ? fromChip(r) : 0;
}
bool writeClock(uint32_t t) {
  uint8_t mode = 0, r[8];
  if (!get(CLOCK, 0x00, &mode, 1)) return false;
  if (mode & 0x22 && !put(CLOCK, 0x00, mode & ~0x22)) return false;     // running, 24 hours
  toChip(t, r);
  Wire.beginTransmission(CLOCK);
  Wire.write((uint8_t)0x03);
  Wire.write(r, 8);
  return Wire.endTransmission() == 0;
}

bool hasTouch() { return touchAddr; }
bool codecWrite(uint8_t reg, uint8_t v) { return put(ES8311, reg, v); }
bool codecRead(uint8_t reg, uint8_t &v) { return get(ES8311, reg, &v, 1); }
bool powerClicked() {
  uint8_t st = 0;
  if (!get(AXP2101, 0x49, &st, 1) || !(st & 0x08)) return false;
  put(AXP2101, 0x49, 0x08);         // writing the bit clears it
  return true;
}
bool bootPressed() { return digitalRead(BOOT_KEY) == LOW; }

}  // namespace board
