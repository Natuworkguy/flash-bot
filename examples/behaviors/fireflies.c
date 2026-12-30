// Fireflies drifting behind its face when the room is dark.
#include "flashbot.h"

#define HOW_MANY 14
static struct { float x, y, seed; } fly[HOW_MANY];
static int out;

void on_start(void) {
  for (int i = 0; i < HOW_MANY; i++) {
    fly[i].x = bot_random(0, BOT_WIDTH);
    fly[i].y = bot_random(0, BOT_HEIGHT);
    fly[i].seed = i * 7.3f;
  }
}

void on_tick(float seconds) {
  float lux = bot_lux();
  int dark = lux >= 0 && lux < bot_option_number("Darker than (lux)", 15, 1, 200);
  if (dark == out) return;
  out = dark;
  if (dark) bot_screen_open(BOT_BEHIND_FACE);
  else bot_screen_close();
}

void on_draw(float seconds) {
  float now = bot_seconds();
  bot_clear(BOT_NOTHING);
  for (int i = 0; i < HOW_MANY; i++) {
    fly[i].x += bot_noise(now * 0.3f, fly[i].seed) * 60 * seconds;
    fly[i].y += bot_noise(fly[i].seed, now * 0.3f) * 60 * seconds;
    if (fly[i].x < -10) fly[i].x = BOT_WIDTH + 9;
    if (fly[i].x > BOT_WIDTH + 10) fly[i].x = -9;
    if (fly[i].y < -10) fly[i].y = BOT_HEIGHT + 9;
    if (fly[i].y > BOT_HEIGHT + 10) fly[i].y = -9;
    float glow = bot_wave_at(now + fly[i].seed, 3);
    bot_circle(fly[i].x, fly[i].y, 6, bot_dim(0xc8e060, glow * 0.25f));
    bot_circle(fly[i].x, fly[i].y, 2, bot_dim(0xf0ff90, 0.2f + glow * 0.8f));
  }
}
