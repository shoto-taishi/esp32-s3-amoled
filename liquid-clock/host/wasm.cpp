#include "../LiquidClock/liquid.h"
using namespace liquid;
static int16_t scr[Clock::SCRATCH]; static Clock c; static Frame f; static Renderer r;
static uint16_t strip[SCREEN_W * 16]; static uint32_t rgba[SCREEN_W * SCREEN_H];
#define X(name) extern "C" __attribute__((export_name(#name)))
X(init) void  init(int h, int m, int h24, int pal) { c.begin(h, m, h24, pal, scr); r.begin(); }
X(step) void  step(float dt, float gx, float gy, int t, float x, float y) { Input i; i.gx = gx; i.gy = gy; i.touch = t; i.tx = x; i.ty = y; c.step(dt, i); }
X(draw) uint32_t * draw() { c.publish(f); for (int y = 0; y < SCREEN_H; y += 16) { r.strip(f, y, 16, strip);
  for (int i = 0; i < SCREEN_W * 16; i++) { uint16_t v = strip[i] >> 8 | strip[i] << 8; uint32_t R = v >> 11, G = v >> 5 & 63, B = v & 31;
    rgba[y * SCREEN_W + i] = 0xFF000000u | (B << 3 | B >> 2) << 16 | (G << 2 | G >> 4) << 8 | (R << 3 | R >> 2); } } return rgba; }
X(settime) void  settime(int h, int m) { c.setTime(h, m); }
X(next) void  next() { c.nextPalette(); }
X(setting) int  setting() { return c.setting(); }
X(saved) int  saved() { int h, m; return c.takeTimeSet(h, m) ? h * 60 + m : -1; }
