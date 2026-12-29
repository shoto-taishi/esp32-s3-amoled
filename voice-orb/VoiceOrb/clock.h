// Time: reading it from a web server's reply, and the registers of the PCF85063 clock chip.
// Plain C++. All times are seconds since 1970.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>

inline uint32_t epochOf(int y, int mo, int d, int h, int mi, int s) {       // months from 1
  y -= mo <= 2;
  const int era = y / 400, yoe = y - era * 400, doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int64_t days = era * 146097LL + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
  return (uint32_t)(days * 86400 + h * 3600 + mi * 60 + s);
}
struct Civil { int y, mo, d, h, mi, s; };
inline Civil civilOf(uint32_t t) {
  Civil c;
  const int z = t / 86400 + 719468, era = z / 146097, doe = z - era * 146097;
  const int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
  c.d = doy - (153 * mp + 2) / 5 + 1;
  c.mo = mp < 10 ? mp + 3 : mp - 9;
  c.y = yoe + era * 400 + (c.mo <= 2);
  c.h = t / 3600 % 24; c.mi = t / 60 % 60; c.s = t % 60;
  return c;
}
constexpr uint32_t TIME_KNOWN = 1735689600;     // anything before 2025 means that the clock was never set

// "Tue, 29 Dec 2026 13:17:20 GMT", 0 if it is something else
inline uint32_t httpDate(const std::string &s) {
  char m[4] = {};
  int d, y, h, mi, sec;
  if (s.size() < 25 || sscanf(s.c_str() + 5, "%d %3s %d %d:%d:%d", &d, m, &y, &h, &mi, &sec) != 6) return 0;
  const char *all = "JanFebMarAprMayJunJulAugSepOctNovDec", *p = strstr(all, m);
  if (!p || (p - all) % 3 || y < 2025 || y > 2090 || d < 1 || d > 31 || h > 23 || mi > 59 || sec > 60) return 0;
  return epochOf(y, (p - all) / 3 + 1, d, h, mi, sec);
}

// The chip's registers 0x03 to 0x0A. The first is a spare byte, which here says that the time is
// ours and in UTC: other firmware may have left local time in the chip.
constexpr uint8_t CLOCK_OURS = 0xA7;
inline void toChip(uint32_t t, uint8_t r[8]) {
  const Civil c = civilOf(t);
  auto bcd = [](int v) { return (uint8_t)(v / 10 << 4 | v % 10); };
  r[0] = CLOCK_OURS; r[1] = bcd(c.s); r[2] = bcd(c.mi); r[3] = bcd(c.h); r[4] = bcd(c.d);
  r[5] = (t / 86400 + 4) % 7; r[6] = bcd(c.mo); r[7] = bcd(c.y - 2000);
}
inline uint32_t fromChip(const uint8_t r[8]) {
  if (r[0] != CLOCK_OURS || r[1] & 0x80) return 0;          // the top bit: it lost power
  auto dec = [](uint8_t v, uint8_t mask) { v &= mask; return (v >> 4) * 10 + (v & 15); };
  const int mo = dec(r[6], 0x1F), d = dec(r[4], 0x3F);
  if (mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
  const uint32_t t = epochOf(2000 + dec(r[7], 0xFF), mo, d, dec(r[3], 0x3F), dec(r[2], 0x7F), dec(r[1], 0x7F));
  return t < TIME_KNOWN ? 0 : t;
}
