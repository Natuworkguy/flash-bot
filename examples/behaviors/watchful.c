// Turns to whatever moves in front of it, and plays a tick when something does. Uses the camera.
#include "flashbot.h"

void on_movement(float how_much, float right, float up) {
  if (bot_talking() || how_much < bot_option_number("How sharp-eyed", 0.12, 0.05, 0.6)) return;
  bot_look_in(right, up, 0.5, BOT_OVERSHOOT);
  if (bot_option_on("Tick", 0)) bot_effect("click");
  bot_wait(1.5);
}
