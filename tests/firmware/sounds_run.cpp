// The robot's notes, effects, easing and colours worked out here, and checked against what they should be.
#include <cmath>
#include <cstdio>
#include <vector>

#include "../../include/flashbot/maths.h"
#include "../../include/flashbot/lights.h"
#include "synth.h"

static int wrong = 0;
#define IS(what) do { if (!(what)) wrong++, printf("%d: %s\n", __LINE__, #what); } while (0)

static std::vector<int16_t> play(const char* notes, const char* with = "flute") {
  bot_instrument as = Synth::instrument(with);
  std::vector<int16_t> mix(Synth::length(notes, as));
  IS(Synth::play(notes, as, mix.data(), mix.size(), nullptr));
  return mix;
}
// How often it crosses upwards through nothing, a second: a plain tone's own pitch.
static float pitch(const std::vector<int16_t>& s, float from, float to) {
  int n = 0;
  for (size_t i = from * Synth::RATE + 1; i < to * Synth::RATE; i++) n += s[i - 1] < 0 && s[i] >= 0;
  return n / (to - from);
}
static double loud(const std::vector<int16_t>& s, float from, float to) {
  double sum = 0;
  size_t a = from * Synth::RATE, b = to * Synth::RATE;
  for (size_t i = a; i < b && i < s.size(); i++) sum += double(s[i]) * s[i];
  return std::sqrt(sum / (b - a));
}

int main() {
  int octave = 4;
  const char* a4 = "A4";
  IS(std::fabs(Synth::hertz(Synth::noteOf(a4, octave)) - 440) < 0.01);
  const char* flat = "Bb3";
  IS(std::fabs(Synth::hertz(Synth::noteOf(flat, octave)) - 233.08) < 0.05 && octave == 3);

  // At 120 a minute a beat is half a second; at 60, one.
  auto two = play("A4 A5");
  IS(std::fabs(pitch(two, .1f, .4f) - 440) < 12 && std::fabs(pitch(two, .6f, .9f) - 880) < 16);
  IS(play("t60 C4:2 R").size() >= 2u * Synth::RATE && play("t60 C4:2 R").size() < 4u * Synth::RATE);
  auto rest = play("t60 A4 R A4");
  IS(loud(rest, .2f, .8f) > 500 && loud(rest, 1.5f, 1.9f) < loud(rest, .2f, .8f) / 10 && loud(rest, 2.2f, 2.8f) > 500);
  // Two parts together are louder than one, and never torn.
  auto both = play("v100 C4+E4+G4:4 ; C5+E5+G5:4 ; C3+G3:4 ; C2:4 ; E5:4 ; G5:4", "organ");
  IS(loud(both, .3f, 1.5f) > loud(play("v100 C4:4", "organ"), .3f, 1.5f));
  for (size_t i = 1; i < both.size(); i++)
    if (std::abs(both[i] - both[i - 1]) > 40000) { IS(!"torn"); break; }
  IS(Synth::length("", Synth::instrument("piano")) == 0 && Synth::length("hello?!", Synth::instrument("piano")) < 40u * Synth::RATE);
  IS(Synth::length("C4:9999", Synth::instrument("piano")) <= size_t(Synth::LONGEST * Synth::RATE) + Synth::RATE);
  for (const char* name : {"coin", "jump", "laser", "zap", "pop", "bubble", "boing", "whoosh", "ding", "chirp", "purr", "heartbeat", "click",
                           "error", "success", "sparkle", "knock", "rain", "engine", "ghost"}) {
    size_t n = Synth::effect(name, nullptr, 0);
    std::vector<int16_t> mix(n);
    Synth::effect(name, mix.data(), n);
    if (!n || n > 12u * Synth::RATE || loud(mix, 0, float(n) / Synth::RATE) < 100) wrong++, printf("the %s: %zu samples\n", name, n);
  }
  IS(Synth::effect("no such thing", nullptr, 0) == 0);

  for (int e = BOT_SMOOTH; e <= BOT_BOUNCE; e++) IS(std::fabs(bot_ease_at(bot_ease(e), 0)) < .001f && std::fabs(bot_ease_at(bot_ease(e), 1) - 1) < .001f);
  float low = 1, high = -1, step = 0;
  for (float x = 0; x < 200; x += .05f) {
    float n = bot_noise(x, 3.7f);
    low = std::fmin(low, n), high = std::fmax(high, n), step = std::fmax(step, std::fabs(n - bot_noise(x + .05f, 3.7f)));
  }
  IS(low >= -1.01f && high <= 1.01f && low < -.3f && high > .3f && step < .25f);
  bot_spring s = {0, 0};
  float most = 0;
  for (int i = 0; i < 300; i++) most = std::fmax(most, bot_spring_to(&s, 10, 100, 10, .02f));
  IS(std::fabs(s.value - 10) < .05f && most > 10.2f);
  bot_average mean = {{0}, 4, 0, 0};
  for (float v : {100.f, 1.f, 2.f, 3.f}) bot_average_of(&mean, v);
  IS(std::fabs(bot_average_of(&mean, 4) - 2.5f) < .001f);
  IS(bot_hsv(0, 1, 1) == 0xff0000 && bot_hsv(1 / 3.f, 1, 1) == 0x00ff00 && bot_hsv(.5f, 0, 1) == 0xffffff);
  IS(bot_mix(0x000000, 0xffffff, .5f) == 0x7f7f7f || bot_mix(0, 0xffffff, .5f) == 0x808080);
  IS(bot_colour("#ff8800") == 0xff8800 && bot_colour("red") != 0 && bot_colour("nope") == 0);
  return wrong != 0;
}
