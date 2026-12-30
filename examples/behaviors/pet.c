// A little pet that lives on: feed it with taps, stroke it, and it gets hungry and sad without you, even switched off.
#include "flashbot.h"

static struct { float food, love; int seen; } pet;

static int minutes_now(void) {
  bot_date d;
  if (!bot_today(&d)) return 0;
  return ((d.year - 2024) * 372 + d.month * 31 + d.day) * 1440 + d.hour * 60 + d.minute;
}

static void keep(void) { bot_save_bytes("pet", &pet, sizeof pet); }

void on_start(void) {
  if (bot_load_bytes("pet", &pet, sizeof pet) != sizeof pet) pet.food = pet.love = 0.8;
  bot_every(300, keep);
}
void on_stop(void) { keep(); }

void on_tick(float seconds) {
  int now = minutes_now();
  if (now && pet.seen && now > pet.seen) {
    float hours = (now - pet.seen) / 60.0f;
    pet.food = bot_clamp(pet.food - hours * 0.08f, 0, 1);
    pet.love = bot_clamp(pet.love - hours * 0.05f, 0, 1);
  }
  if (now) pet.seen = now;
  bot_style s = bot_style_usual();
  float mood = (pet.food + pet.love) / 2;
  s.left = s.right = bot_mix(0x6a7480, bot_eye_colour(), mood);
  s.cheeks = pet.love > 0.7f ? (pet.love - 0.7f) * 2.5f : 0;
  s.brow = pet.food < 0.3f ? 18 : 0;
  s.brow_tilt = -14;
  bot_style_ease(&s, 1);
  if (pet.food < 0.15f && bot_doing() == BOT_IDLE && bot_chance() < 0.0008f) bot_babble("hungry hungry"), bot_face("sad", 2);
}

void on_touch(bot_touch how) {
  if (how == BOT_TAP) pet.food = bot_clamp(pet.food + 0.1f, 0, 1), bot_effect("pop"), bot_babble("yum");
  if (how == BOT_STROKE_FORWARD) pet.love = bot_clamp(pet.love + 0.15f, 0, 1), bot_babble("mrrr");
  bot_log("food %.0f%%, love %.0f%%", pet.food * 100, pet.love * 100);
}
