// Says hi when you stroke its head, and wiggles when you press Run.
#include "flashbot.h"

void on_touch(bot_touch how) {
  if (how != BOT_STROKE_FORWARD) return;
  bot_lights(BOT_RAINBOW, 0, 3);
  bot_say("Hi there!");
}

// Run on the Flash Bot page, from a card, or "run hello" said to Flash.
void on_run(const char *words) {
  bot_shake_head(3, 20, 0.3);
  bot_head_wait();
  bot_home();
}
