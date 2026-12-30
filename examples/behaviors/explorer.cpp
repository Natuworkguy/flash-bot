// Direct access, in C++: lists what answers on its buses and how its servos are, on its screen when you Run it.
#include "flashbot_direct.h"

#include <string>
#include <vector>

struct Known {
  uint8_t address;
  const char *name;
};
static const std::vector<Known> parts = {
    {0x10, "compass"}, {0x21, "camera"},   {0x23, "light"},       {0x34, "power"}, {0x36, "speaker"}, {0x38, "screen touch"},
    {0x40, "mic"},     {0x41, "battery"},  {0x50, "NFC"},         {0x51, "clock"}, {0x58, "pins"},    {0x68, "head touch"},
    {0x69, "motion"},  {0x6f, "body"},     {0x71, "body"},
};

static std::string on_bus(bot_bus bus) {
  uint8_t found[32];
  int n = bot_i2c_scan(bus, found, 32);
  std::string said;
  for (int i = 0; i < n && i < 32; i++) {
    char hex[8];
    snprintf(hex, sizeof hex, "%02X", found[i]);
    std::string name = hex;
    if (bus == BOT_INSIDE)
      for (const Known &k : parts)
        if (k.address == found[i]) name = k.name;
    said += (said.empty() ? "" : ", ") + name;
  }
  return said.empty() ? "nothing" : said;
}

void on_run(const char *words) {
  bot_screen_open(BOT_WHOLE_SCREEN);
  bot_clear(0x101214);
  bot_font_set(BOT_CLEAR, 14);
  int y = bot_text_box(16, 16, 288, ("Inside: " + on_bus(BOT_INSIDE)).c_str(), 0xf5f4ef);
  y = bot_text_box(16, y + 14, 288, ("Port A: " + on_bus(BOT_PORT_A)).c_str(), 0x8fb4ff);
  for (int servo = 1; servo <= 2; servo++) {
    uint8_t now[2] = {0, 0};
    bot_servo_read(servo, 62, now, 2);  // its volts (tenths) and degrees C
    char line[80];
    snprintf(line, sizeof line, "Servo %d at %d, %.1f V, %d C", servo, bot_servo_at(servo), now[0] / 10.0, now[1]);
    y = bot_text_box(16, y + 14, 288, line, 0xffcc80);
  }
  bot_screen_show();
  bot_wait(12);
  bot_screen_close();
}
