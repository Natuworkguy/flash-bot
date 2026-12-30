// A face of your own: big square eyes with pupils and eyebrows, in colours you pick on the page.
#include "flashbot.h"

static void wear(void) {
  bot_style s = bot_style_usual();
  s.left = s.right = bot_option_colour("Eyes", 0x7ee0c0);
  s.mouth = s.left;
  s.background = bot_option_colour("Background", 0x101820);
  s.width = s.height = bot_option_number("Eye size", 56, 20, 90);
  s.apart = 110;
  s.round = bot_option_number("Roundness", 0.35, 0, 1);
  s.pupil = bot_option_number("Pupils", 0.4, 0, 0.9);
  s.pupil_colour = s.background;
  s.brow = bot_option_on("Eyebrows", 1) ? 16 : 0;
  s.cheeks = bot_option_on("Blushing", 0) ? 0.7 : 0;
  s.gaze_reach = 1.4;
  bot_style_ease(&s, 0.6);
}

void on_start(void) { wear(); }
void on_option(const char *name) { wear(); }

// Cross while someone holds it upside down.
void on_side(bot_side now, bot_side before) {
  if (now == BOT_UPSIDE_DOWN) bot_face_hold(BOT_EYES_ANGRY, BOT_MOUTH_FROWN, 0);
  else bot_face_done();
}
