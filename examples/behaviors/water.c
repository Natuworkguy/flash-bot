// Reminds you to drink water: ask Yes or No on its screen, and keep count for the day.
#include "flashbot.h"

static void remind(void) {
  bot_date now;
  if (!bot_today(&now) || now.hour < 9 || now.hour >= 21 || bot_talking() || bot_doing() == BOT_ASLEEP) return;
  int today = now.month * 100 + now.day;
  if (bot_load_number("day", 0) != today) bot_save_number("day", today), bot_save_number("glasses", 0);
  bot_effect("bubble");
  int answer = bot_question("Did you have a glass of water?", 25);
  if (answer != 1) return;
  int glasses = bot_load_number("glasses", 0) + 1, goal = bot_option_number("Glasses a day", 8, 1, 16);
  bot_save_number("glasses", glasses);
  bot_lights_bar(glasses / (float)goal, 0x4db8ff, 4);
  if (glasses == goal) bot_face("love", 3), bot_play("t160 C5 E5 G5 C6:2");
  bot_log("%d of %d today", glasses, goal);
}

void on_tick(float seconds) {
  static float since;
  since += seconds;
  if (since < bot_option_number("Minutes between", 60, 5, 240) * 60) return;
  since = 0;
  remind();
}
void on_run(const char *words) { remind(); }
