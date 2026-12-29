// Desktop checks for the simulation core. Run: g++ -O2 -fsanitize=address,undefined host/test.cpp LiquidClock/liquid.cpp && ./a.out
#include "../LiquidClock/liquid.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
using namespace liquid;
static int16_t scr[Clock::SCRATCH]; static Clock c; static Frame f; static Renderer r; static uint16_t buf[SCREEN_W * 16];
static int fails = 0;
#define CHECK(x, ...) do { if (!(x)) { fails++; printf("FAIL %s: ", #x); printf(__VA_ARGS__); puts(""); } } while (0)
static void run(int n, Input in) { for (int i = 0; i < n; i++) c.step(1 / 60.f, in); }
static float worst() { float w = 9; for (int i = 0; i < c.particles(); i++) { float x = c.px()[i], y = c.py()[i]; 
  CHECK(x >= 1 && x <= NX - 1 && y >= 1 && y <= NY - 1, "particle outside at %f %f", x, y); w = fminf(w, c.sdfAt(x, y)); } return w; }
static float meanX() { float s = 0; for (int i = 0; i < c.particles(); i++) s += c.px()[i]; return s / c.particles(); }
static float meanY() { float s = 0; for (int i = 0; i < c.particles(); i++) s += c.py()[i]; return s / c.particles(); }
static void tap(float x, float y) { Input in; in.touch = true; in.tx = x; in.ty = y; run(5, in); in.touch = false; run(5, in); }
int main(int argc, char **argv) {
  const int shard = argc > 1 ? atoi(argv[1]) : 0, shards = argc > 2 ? atoi(argv[2]) : 1;   // split the day to run in parallel
  c.begin(23, 59, true, 0, scr); r.begin();
  Input down; run(300, down);
  CHECK(meanY() > NY * .6f, "settles low, got %f", meanY());
  Input in; in.gx = -1; in.gy = 0; run(300, in); CHECK(meanX() < NX * .42f, "tilts left, got %f", meanX());
  in.gx = 1; run(300, in); CHECK(meanX() > NX * .58f, "tilts right, got %f", meanX());
  in.gx = 0; in.gy = -1; run(300, in); CHECK(meanY() < NY * .42f, "upside down, got %f", meanY());
  in.gy = 0; run(300, in);
  // Liquid squeezed into a closed loop can sit a few pixels under the stroke, where the digit
  // covers it. Half a cell (4 px of a 31 px stroke) a second after the shaking is the limit.
  // Every minute of the day under violent shaking.
  srand(1 + shard); int deep = 0;
  for (int t = 1440 * shard / shards; t < 1440 * (shard + 1) / shards; t++) {
    c.setTime(t / 60, t % 60);
    for (int k = 0; k < 60; k++) { in.gx = rand() % 600 / 100.f - 3; in.gy = rand() % 600 / 100.f - 3; in.touch = k > 20 && k < 40; in.tx = rand() % 368; in.ty = rand() % 448; c.step((4 + rand() % 40) / 1000.f, in); }
    in.touch = false; run(5, down);
    float w = worst(); if (w < -.3f) { float first = w; run(60, down); w = worst(); printf("%02d:%02d depth %.2f, a second later %.2f\n", t / 60, t % 60, first, w); deep += w < -.5f; }
    if (t % 8 == 0) { c.publish(f); for (int y = 0; y < SCREEN_H; y += 16) r.strip(f, y, 16, buf); }
  }
  CHECK(deep == 0, "%d minutes left liquid inside a digit", deep);
  // Gestures.
  c.begin(9, 58, true, 0, scr); int h, m; run(60, down);
  tap(180, 200); tap(180, 200); CHECK(c.palette() == 1, "double tap"); CHECK(c.takePrefsChanged(), "prefs");
  in = down; in.touch = true; in.tx = 180; in.ty = 200; run(60, in); CHECK(c.setting(), "hold opens"); in.touch = false; run(10, in);
  c.setTime(1, 1);
  in.touch = true; in.ty = 100; for (int i = 0; i < 40; i++) { in.ty -= 2; c.step(1 / 60.f, in); } in.touch = false; run(10, in);
  in.touch = true; in.ty = 300; for (int i = 0; i < 40; i++) { in.ty -= 2; c.step(1 / 60.f, in); } in.touch = false; run(10, in);
  tap(180, 200); tap(180, 200); CHECK(!c.use24h(), "12h");
  CHECK(!c.takeTimeSet(h, m), "not saved yet");
  in.touch = true; in.tx = 180; in.ty = 200; run(60, in); in.touch = false; run(5, in);
  CHECK(!c.setting(), "hold closes"); CHECK(c.takeTimeSet(h, m), "saved"); // 80 px of drag: 18 px to count as a drag, then 26 px a step, so two steps each.
  CHECK(h == 11 && m == 0, "got %d:%d", h, m);
  printf("%d particles, %d failures\n", c.particles(), fails); return fails != 0;
}
