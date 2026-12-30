// Direct access: an old television, its lines and flicker laid over everything it shows.
#include "flashbot_direct.h"

static volatile int on = 1;
void on_run(const char *words) { on = !on; }

// The finished picture, just before it goes to the glass. It is called on the robot's own loop: quick, and no waiting.
void on_frame(uint16_t *pixels, int width, int height) {
  static int roll;
  if (!on) return;
  roll = (roll + 3) % height;
  for (int y = 0; y < height; y++) {
    int bar = (y + roll) % height < 24;
    if (!(y & 1) && !bar) continue;
    uint16_t *row = pixels + y * width;
    // Each pixel is two bytes the other way round: halved in place, its colours' top bits kept apart.
    for (int x = 0; x < width; x++) {
      uint16_t p = __builtin_bswap16(row[x]);
      p = bar ? (uint16_t)(p | 0x2104) : (uint16_t)((p >> 1) & 0x7bef);
      row[x] = __builtin_bswap16(p);
    }
  }
}
