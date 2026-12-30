// Cat eyes in pixel art, purring while you rest your hand on it.
#include "flashbot.h"

static const char *eye =
    "..gggg..\n"
    ".gggggg.\n"
    "gggkkggg\n"
    "gggkkggg\n"
    "gggkkggg\n"
    "gggkkggg\n"
    ".gggggg.\n"
    "..gggg..";

void on_start(void) { bot_eyes_art(eye, NULL, "g=9ad14b k=101010", 9); }

void on_tick(float seconds) {
  static float held;
  held = bot_touched() ? held + seconds : 0;
  if (held > 0.8 && !bot_sound_playing()) {
    bot_effect("purr");
    bot_face_hold(BOT_EYES_HAPPY, BOT_MOUTH_SMILE, 1.5);
    bot_lights(BOT_BREATHE, 0xffb060, 2);
  }
}
