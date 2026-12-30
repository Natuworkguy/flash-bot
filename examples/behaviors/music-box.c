// Plays a tune of parts and instruments when you tap the front, middle or back of its head, dancing along.
#include "flashbot.h"

static const char *songs[] = {
    "t126 v70 E5 D5 C5:2 E5 D5 C5:2 ; C3:2 G3:2 C3:2 G3:2",
    "t96 v70 C4+E4+G4:2 A3+C4+E4:2 F3+A3+C4:2 G3+B3+D4:2 ; C5:0.5 G4:0.5 E5:0.5 G4:0.5 A4:0.5 E5:0.5 C5:0.5 E5:0.5 "
    "F4:0.5 C5:0.5 A4:0.5 C5:0.5 G4:0.5 D5:0.5 B4:0.5 D5:0.5",
    "t150 v70 G4 C5 E5 G5:1.5 E5:0.5 G5:3 ; C3 G3 C3 G3 C3 G3 C4:2",
};
static const char *instruments[] = {"bell", "piano", "flute"};

void on_zone(bot_zone where, int firmly) {
  if (!firmly || bot_sound_playing()) return;
  bot_mouth_follows(1);
  bot_play_with(songs[where], instruments[where]);
  const bot_place_to_look sway[] = {{-14, 8, 0.5, BOT_SMOOTH}, {14, 8, 0.5, BOT_SMOOTH}};
  bot_look_along(sway, 2, 0);
  bot_lights(BOT_SPIN, bot_hsv(where / 3.0f, 0.7, 1), 0);
  bot_sound_wait();
  bot_home();
  bot_lights(BOT_LIGHTS_OFF, 0, 0);
}
