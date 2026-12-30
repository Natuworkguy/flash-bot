// Two robots, one bell: tap the front of one's head and the others look up and ring. (One robot rings by itself.)
#include "flashbot.h"

static void ring(const char *why) {
  bot_wake();
  bot_play_with("t120 E5:1.5 C5:2.5", "bell");
  bot_card("hello", "Ding dong", why);
  bot_lights(BOT_FLASH, 0xffd070, 3);
}

void on_zone(bot_zone where, int firmly) {
  static float last = -10;
  if (where != BOT_FRONT || firmly < 2 || bot_seconds() - last < 5) return;
  last = bot_seconds();
  bot_tell_robots("ding");
  ring("Rung here");
}

void on_message(const char *from, const char *text) {
  if (!strcmp(from, "robot") && !strcmp(text, "ding")) ring("Rung at another robot");
}
