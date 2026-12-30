// Pong against the robot: Run it, then slide a finger up and down. Hold the screen to leave.
#include "flashbot.h"

static float ball_x, ball_y, fast_x, fast_y, mine, its;
static int me, robot, playing;

static void serve(int to_me) {
  ball_x = 160, ball_y = 120;
  fast_x = to_me ? -130 : 130;
  fast_y = bot_random(-90, 90);
}

void on_run(const char *words) {
  playing = 1, me = robot = 0;
  mine = its = 120;
  serve(1);
  bot_screen_open(BOT_WHOLE_SCREEN);
  bot_effect("sparkle");
}

void on_finger(bot_finger what, int x, int y) { mine = y; }

// Woken or spoken to: the game is over.
void on_state(bot_state now, bot_state before) {
  if (playing && (now == BOT_LISTENING || now == BOT_ASLEEP)) playing = 0, bot_screen_close();
}

static void point(int to_me) {
  if (to_me) me++;
  else robot++;
  bot_effect(to_me ? "coin" : "error");
  bot_lights(BOT_FLASH, to_me ? 0x62c073 : 0xe5484d, 0.8);
  serve(!to_me);
  if (me < 5 && robot < 5) return;
  playing = 0;
  bot_screen_close();
  bot_face(me > robot ? "sad" : "excited", 3);
  bot_tune(me > robot ? 1 : 2);
  int best = bot_load_number("wins", 0) + (me > robot);
  bot_save_number("wins", best);
  bot_show(me > robot ? "You win" : "I win", best ? "You keep a tally with me." : "Again?");
  bot_log("%d to %d, %d wins of yours", me, robot, best);
}

void on_draw(float s) {
  float level = bot_option_number("How good it is", 5, 1, 10);
  ball_x += fast_x * s, ball_y += fast_y * s;
  if (ball_y < 6 || ball_y > 234) fast_y = -fast_y, ball_y = bot_clamp(ball_y, 6, 234);
  its += bot_clamp(ball_y - its, -25 * level * s, 25 * level * s);
  if (fast_x < 0 && ball_x < 22 && ball_x > 8 && fabsf(ball_y - mine) < 30) {
    fast_x = -fast_x * 1.06f, fast_y += (ball_y - mine) * 3;
    bot_tone(440, 0.04);
  }
  if (fast_x > 0 && ball_x > 298 && ball_x < 312 && fabsf(ball_y - its) < 30) {
    fast_x = -fast_x * 1.06f, fast_y += (ball_y - its) * 3;
    bot_tone(330, 0.04);
  }
  bot_clear(0x0c0e12);
  for (int y = 8; y < 240; y += 20) bot_box(159, y, 2, 10, 0, 0x30343c);
  bot_font_set(BOT_BOLD, 24);
  bot_text_align(BOT_CENTRE);
  bot_textf(110, 30, 0x8a909c, "%d", me);
  bot_textf(210, 30, 0x8a909c, "%d", robot);
  bot_box(10, mine - 26, 8, 52, 4, 0xf5f4ef);
  bot_box(302, its - 26, 8, 52, 4, bot_eye_colour());
  bot_circle(ball_x, ball_y, 6, 0xffcc4d);
  if (ball_x < -10) point(0);
  else if (ball_x > 330) point(1);
}
