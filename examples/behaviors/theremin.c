// An instrument you play with a hand in front of its face: nearer is higher. Run starts and stops it.
#include "flashbot.h"

static int on;
static float hertz = 220, wanted = 220, loud, phase;

void on_run(const char *words) {
  on = !on;
  bot_stream(on);
  if (!on) bot_lights(BOT_LIGHTS_OFF, 0, 0);
}

void on_tick(float seconds) {
  if (!on) return;
  int near = bot_near();
  static const char *scale[] = {"C4", "D4", "E4", "G4", "A4", "C5", "D5", "E5", "G5", "A5"};
  loud = bot_follow(loud, near > 8 ? 0.5f : 0, 0.15f, seconds);
  if (near > 8) wanted = bot_note(scale[(int)bot_map(bot_clamp(near, 8, 99), 8, 100, 0, 10)]);
  bot_lights(BOT_SOLID, bot_hsv(near / 130.0f, 0.8f, loud * 2), 0);
}

// The sound itself, made as it plays: 24,000 samples a second.
void on_sound(int16_t *samples, int count) {
  for (int i = 0; i < count; i++) {
    hertz += (wanted - hertz) * 0.0015f;
    phase += hertz / BOT_SOUND_RATE;
    if (phase > 1) phase -= 1;
    samples[i] = (int16_t)((sinf(phase * 6.2832f) + 0.3f * sinf(phase * 12.566f)) * 20000 * loud);
  }
}
