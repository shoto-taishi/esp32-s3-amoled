// Drivers for the Waveshare ESP32-S3-Touch-AMOLED-1.8, V1 and V2.
// Pins and start-up sequences follow Waveshare's own repository:
// https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.8
#pragma once
#include <stdint.h>

namespace board {

enum class Revision { V1_SH8601, V2_CO5300, Unknown };

bool begin();                       // false if the display bus could not start
Revision revision();
bool hasMotion();
bool hasRtc();

// Display. Strips are full width; buffers come from stripBuffer() and are sent by DMA.
constexpr int STRIP_ROWS = 16;
uint16_t *stripBuffer();            // waits for a free buffer
void sendStrip(int y, uint16_t *pixels);
void brightness(uint8_t level);

// Sensors. All of these share one I2C bus, so call them from one task only.
bool readAccel(float &x, float &y, float &z);   // g, chip axes
bool readTouch(float &x, float &y);             // pixels, false when not touched
bool readClock(int &h, int &m, int &s);         // false if the RTC lost its time
bool writeClock(int h, int m, int s);
struct Power { bool ok, usb, battery; int percent; };
Power readPower();
bool bootPressed();

}  // namespace board
