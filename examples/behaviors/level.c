// A spirit level: Run it, then tip the robot. It dings when it stands straight.
#include "flashbot.h"

static bot_spring across;
static int on, straight;

void on_run(const char *words) {
  on = !on;
  if (on) bot_screen_open(BOT_WHOLE_SCREEN);
  else bot_screen_close();
}

void on_draw(float seconds) {
  float x, y, z;
  bot_tilt(&x, &y, &z);
  float degrees = atan2f(x, y) * 57.3f;
  float at = bot_spring_to(&across, bot_clamp(degrees * 6, -120, 120), 60, 9, seconds);
  int now = fabsf(degrees) < 0.7f;
  if (now && !straight) bot_effect("ding");
  straight = now;
  uint32_t colour = now ? 0x62c073 : 0xf2b64c;
  bot_clear(0x101214);
  bot_box(20, 100, 280, 40, 20, 0x22262c);
  bot_box(159, 96, 2, 48, 0, 0x5a606a);
  bot_circle(160 - at, 120, 16, colour);
  bot_text_align(BOT_CENTRE);
  bot_font_set(BOT_PLAIN, 18);
  bot_textf(160, 190, 0xf5f4ef, "%.1f degrees", fabsf(degrees));
}
