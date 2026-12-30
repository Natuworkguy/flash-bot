// Direct access: a strip of WS2812 lights on port B (pin 9), a rainbow that follows its head as it turns.
#include "flashbot_direct.h"

#define MOST 120
static uint32_t strip[MOST];

void on_start(void) {
  bot_port_power(1);
  bot_ticks(40);
}

void on_tick(float seconds) {
  int count = bot_option_number("Lights on it", 30, 1, MOST);
  float bright = bot_option_number("Brightness", 0.25, 0, 1), right, up;
  bot_head_at(&right, &up);
  for (int i = 0; i < count; i++) strip[i] = bot_hsv(i / (float)count + right / 140, 0.9, bright);
  bot_pin_leds(9, strip, count);
}

void on_stop(void) {
  memset(strip, 0, sizeof strip);
  bot_pin_leds(9, strip, MOST);
}
