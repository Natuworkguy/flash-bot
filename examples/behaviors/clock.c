// A big clock in place of its face while nothing goes on, with the seconds on its lights.
#include "flashbot.h"

static float shown;

void on_tick(float seconds) {
  int quiet = bot_doing() == BOT_IDLE && bot_doing_for() > bot_option_number("After (seconds)", 20, 3, 300);
  if (quiet && !shown) bot_screen_open(BOT_INSTEAD_OF_FACE), shown = bot_seconds();
  else if (!quiet && shown) bot_screen_close(), shown = 0;
}

void on_draw(float seconds) {
  bot_date now;
  bot_clear(BOT_NOTHING);
  if (!bot_today(&now)) return;
  uint32_t colour = bot_option_colour("Colour", 0xf5f4ef);
  int hour = now.hour;
  if (bot_option_on("12 hours", 1)) hour = hour % 12 ? hour % 12 : 12;
  bot_text_align(BOT_CENTRE);
  bot_font_set(BOT_CLEAR, 72);
  bot_textf(BOT_WIDTH / 2, 104, colour, "%d:%02d", hour, now.minute);
  static const char *days[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
  bot_font_set(BOT_PLAIN, 12);
  bot_textf(BOT_WIDTH / 2, 168, bot_dim(colour, 0.6), "%s %d/%d", days[now.weekday], now.month, now.day);
}

void on_lights(float seconds, uint32_t lights[12]) {
  bot_date now;
  if (!shown || !bot_today(&now)) return;
  for (int i = 0; i < 12; i++) lights[i] = i <= now.second / 5 ? bot_dim(bot_option_colour("Colour", 0xf5f4ef), 0.4) : 0;
}
