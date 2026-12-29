// Drivers for the Waveshare ESP32-S3-Touch-AMOLED-1.8, V1 and V2.
// Pins and start-up sequences follow Waveshare's own repository:
// https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.8
#pragma once
#include <stdint.h>

#include "charger.h"

namespace board {

enum class Revision { V1_SH8601, V2_CO5300, Unknown };

bool begin();                       // false if the display bus could not start
Revision revision();
bool hasTouch();

// Display. Strips are full width; buffers come from stripBuffer() and are sent by DMA.
constexpr int STRIP_ROWS = 16;
uint16_t *stripBuffer(int ahead = 0);         // waits for a free buffer; 1: for the one after the next
void sendStrip(int y, uint16_t *pixels, int x0 = 0, int x1 = 368);     // even columns
void brightness(uint8_t level);
void panelSleep();
void panelWake();

// Light sleep: the chip stops until the time is up, BOOT is pressed or, if wanted, the screen is
// touched. PWR and USB reach only the power chip, so look at those after each nap. There is
// always a time, so that nothing can keep the board from waking up.
bool nap(uint32_t ms, bool touchWakes);
void powerOff();                    // PWR or a charger starts the board again. Returns if it did not work

// Sensors. All of these share one I2C bus, so call them from one task only.
bool readTouch(float &x, float &y);             // pixels, false when not touched
Charge readPower();                 // call every few seconds
bool bootPressed();
bool powerClicked();                // true once after each short press of PWR
uint32_t readClock();               // seconds since 1970 from the clock chip, 0 if it was never set
bool writeClock(uint32_t t);
bool codecWrite(uint8_t reg, uint8_t v);      // ES8311 audio chip
bool codecRead(uint8_t reg, uint8_t &v);

}  // namespace board
