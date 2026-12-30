// Its lights and mouth move to the music it hears; two claps turn them on and off. Uses the microphone.
#include "flashbot.h"

static int on = 1;
static float bands[12];

void on_clap(int how_many) {
  if (how_many < 2) return;
  on = !on;
  bot_face(on ? "excited" : "sleepy", 1.5);
}

void on_tick(float seconds) {
  float now[12];
  if (!bot_bands(now, 12)) return;
  for (int i = 0; i < 12; i++) bands[i] = now[i] > bands[i] ? now[i] : bot_follow(bands[i], now[i], 0.4, seconds);
}

void on_lights(float seconds, uint32_t lights[12]) {
  float turn = bot_seconds() * 0.05f;
  for (int i = 0; i < 12; i++) lights[i] = on ? bot_hsv(turn + i / 12.0f, 0.85, bands[i]) : 0;
}
