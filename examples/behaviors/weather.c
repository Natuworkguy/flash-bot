// The weather at a place you set, on its face each morning or when you Run it. Uses the internet.
#include "flashbot.h"

BOT_STACK(8192);

static int ask(float *degrees, int *code) {
  char url[220], answer[2048];
  snprintf(url, sizeof url, "https://api.open-meteo.com/v1/forecast?latitude=%.2f&longitude=%.2f&current=temperature_2m,weather_code&temperature_unit=%s",
           bot_option_number("Latitude", 37.77, -90, 90), bot_option_number("Longitude", -122.42, -180, 180),
           bot_option_choice("Degrees", 0, "Fahrenheit,Celsius") ? "celsius" : "fahrenheit");
  if (bot_web_get(url, answer, sizeof answer) < 0 || bot_web_status() != 200) return 0;
  *degrees = bot_json_number(answer, "current.temperature_2m", -999);
  *code = bot_json_number(answer, "current.weather_code", 0);
  return *degrees > -999;
}

void on_run(const char *words) {
  float degrees;
  int code;
  if (!ask(&degrees, &code)) {
    bot_card("warn", "No weather", "I couldn't reach it.");
    return;
  }
  int rain = code >= 51, cloud = code >= 2;
  uint32_t top = rain ? 0x2c3a4a : cloud ? 0x4a6078 : 0x2f7fd0;
  bot_screen_open(BOT_WHOLE_SCREEN);
  for (float t = 0; t < 8; t += 0.04f) {
    bot_gradient(0, 0, 320, 240, top, bot_mix(top, 0xffffff, 0.35), 1);
    if (!rain) bot_circle(96, 100, 34 + 2 * sinf(t * 2), 0xffd35a);
    if (cloud) {
      float x = 100 + 6 * sinf(t);
      bot_circle(x, 112, 24, 0xf2f4f7), bot_circle(x + 30, 102, 30, 0xf2f4f7), bot_circle(x + 60, 114, 22, 0xf2f4f7);
      bot_box(x, 112, 62, 24, 12, 0xf2f4f7);
    }
    for (int i = 0; rain && i < 12; i++) {
      float y = fmodf(t * 160 + i * 37, 80);
      bot_line(92 + i * 8, 140 + y, 90 + i * 8, 150 + y, 2, 0xa8d4ff);
    }
    bot_text_align(BOT_LEFT);
    bot_font_set(BOT_CLEAR, 56);
    bot_textf(200, 110, 0xffffff, "%.0f", degrees);
    bot_circle(200 + bot_text_width("00") + 8, 90, 5, 0xffffff);
    bot_screen_show();
    bot_wait(0.04);
  }
  bot_screen_close();
}

static void morning(void) { on_run(""); }
void on_start(void) { bot_daily(8, 0, morning); }
