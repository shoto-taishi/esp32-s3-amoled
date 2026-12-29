// Reads the battery through the AXP2101 power chip. Plain C++, so that host/test.cpp can run it
// against a pretend chip. Register numbers follow the AXP2101 datasheet V1.0.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string>

struct Charge {
  bool ok = false, usb = false, battery = false;
  int percent = 0, millivolts = 0;
  enum { Off, Charging, Full, Paused } state = Off;       // Off: running from the battery
};

template <class Get, class Put> class Charger {          // bool get(reg, uint8_t &v), bool put(reg, v)
 public:
  Charger(Get g, Put p) : get(g), put(p) {}

  // The board charges well with the settings its power chip starts with, so leave those alone.
  // This only turns on what is needed to read the battery.
  bool begin() {
    return set(0x68, 0xFE, 1) &&                // look for a battery
           set(0x18, 0xF7, 0x08) &&             // fuel gauge
           set(0x30, 0xFE, 0x01);               // measure its voltage
  }

  Charge read() {                               // every few seconds
    Charge c;
    uint8_t s1 = 0, s2 = 0, pc = 0;
    if (!get(0x00, s1) || !get(0x01, s2) || !get(0xA4, pc)) return c;
    c.ok = true;
    c.usb = s1 & 0x20;
    c.battery = s1 & 0x08;
    c.percent = pc > 100 ? 100 : pc;
    c.millivolts = pair(0x34);
    const int phase = s2 & 7, flow = s2 >> 5 & 3;
    if (!c.usb || !c.battery) { still = 0; return c; }
    if (phase == 4) c.state = Charge::Full;
    else if (flow == 1 || (phase >= 1 && phase <= 3) || ++still < 3) c.state = Charge::Charging;    // it rests for a moment at times
    else c.state = Charge::Paused;
    if (c.state != Charge::Paused && (phase == 4 || flow == 1 || (phase >= 1 && phase <= 3))) still = 0;
    return c;
  }

 private:
  bool set(uint8_t reg, uint8_t keep, uint8_t bits) { uint8_t v = 0; return get(reg, v) && put(reg, (v & keep) | bits); }
  int pair(uint8_t reg) { uint8_t h = 0, l = 0; return get(reg, h) && get(reg + 1, l) ? (h & 0x3F) << 8 | l : 0; }
  Get get; Put put;
  int still = 0;
};

// Works out when the battery will be full from how fast the percentage climbs.
class TimeToFull {
 public:
  int minutes(const Charge &c, uint32_t ms) {               // -1 until it is known
    if (c.state != Charge::Charging) { last = -1; perStep = 0; return -1; }
    if (last < 0 || c.percent < last) { last = c.percent; perStep = 0; since = 0; steps = -1; }
    else if (c.percent > last) {
      if (steps < 0) { since = ms; steps = 0; }             // the first step was already under way
      else { steps += c.percent - last; perStep = (ms - since) / 60000.0f / steps; }
      last = c.percent;
    }
    if (steps < 2 || perStep <= 0) return -1;
    float m = 0;                                            // the last part goes more slowly
    for (int p = c.percent; p < 100; p++) m += perStep * (p < 85 ? 1 : 1 + (p - 85) * .12f);
    return m < 1 ? 1 : (int)m;
  }
 private:
  int last = -1, steps = -1;
  uint32_t since = 0;
  float perStep = 0;
};
