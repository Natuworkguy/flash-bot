// flashbot/maths.h, and the colours of lights.h: nothing of the robot in them.
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "../../include/flashbot.h"

static uint32_t rgb(float r, float g, float b) {
  return bot_rgb((int)lroundf(r * 255), (int)lroundf(g * 255), (int)lroundf(b * 255));
}

extern "C" {

float bot_ease_at(bot_ease how, float k) {
  k = bot_clamp(k, 0, 1);
  switch (how) {
    case BOT_STEADY: return k;
    case BOT_SLOW_START: return k * k * k;
    case BOT_SLOW_END: return 1 - (1 - k) * (1 - k) * (1 - k);
    case BOT_OVERSHOOT: {
      float j = k - 1;
      return 1 + 2.7f * j * j * j + 1.7f * j * j;
    }
    case BOT_BOUNCE: {
      const float n = 7.5625f, d = 2.75f;
      if (k < 1 / d) return n * k * k;
      if (k < 2 / d) return k -= 1.5f / d, n * k * k + .75f;
      if (k < 2.5f / d) return k -= 2.25f / d, n * k * k + .9375f;
      return k -= 2.625f / d, n * k * k + .984375f;
    }
    default: return k * k * (3 - 2 * k);
  }
}

// Smooth noise: a slope at each whole point, blended between.
static float slope(int x, int y, float dx, float dy) {
  uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
  h = (h ^ h >> 13) * 1274126177u;
  float a = (h ^ h >> 16) * (6.2831853f / 4294967296.0f);
  return cosf(a) * dx + sinf(a) * dy;
}
float bot_noise(float x, float y) {
  int ix = (int)floorf(x), iy = (int)floorf(y);
  float fx = x - ix, fy = y - iy;
  float u = fx * fx * fx * (fx * (fx * 6 - 15) + 10), v = fy * fy * fy * (fy * (fy * 6 - 15) + 10);
  float a = bot_lerp(slope(ix, iy, fx, fy), slope(ix + 1, iy, fx - 1, fy), u);
  float b = bot_lerp(slope(ix, iy + 1, fx, fy - 1), slope(ix + 1, iy + 1, fx - 1, fy - 1), u);
  return bot_clamp(bot_lerp(a, b, v) * 1.5f, -1, 1);
}

float bot_spring_to(bot_spring* s, float target, float stiff, float damp, float frame) {
  // In small steps, so a slow frame can't throw it off.
  for (float left = fminf(frame, 0.5f); left > 0; left -= 0.005f) {
    float dt = fminf(left, 0.005f);
    s->speed += ((target - s->value) * stiff - s->speed * damp) * dt;
    s->value += s->speed * dt;
  }
  return s->value;
}

float bot_average_of(bot_average* a, float value) {
  int most = a->count < 1 ? 8 : a->count > 16 ? 16 : a->count;
  a->kept[a->next % most] = value;
  a->next = (a->next + 1) % most;
  if (a->have < most) a->have++;
  float sum = 0;
  for (int i = 0; i < a->have; i++) sum += a->kept[i];
  return sum / a->have;
}

// --- Colours ------------------------------------------------------------------------------------------------

static int part(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
uint32_t bot_rgb(int red, int green, int blue) { return (uint32_t)part(red) << 16 | (uint32_t)part(green) << 8 | (uint32_t)part(blue); }
uint32_t bot_hsv(float h, float s, float v) {
  h = (h - floorf(h)) * 6;
  s = bot_clamp(s, 0, 1), v = bot_clamp(v, 0, 1);
  int i = (int)h % 6;
  float f = h - floorf(h), p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
  switch (i) {
    case 0: return rgb(v, t, p);
    case 1: return rgb(q, v, p);
    case 2: return rgb(p, v, t);
    case 3: return rgb(p, q, v);
    case 4: return rgb(t, p, v);
    default: return rgb(v, p, q);
  }
}
uint32_t bot_mix(uint32_t from, uint32_t to, float k) {
  k = bot_clamp(k, 0, 1);
  uint32_t out = 0;
  for (int shift = 0; shift <= 16; shift += 8) {
    float a = (from >> shift) & 255, b = (to >> shift) & 255;
    out |= (uint32_t)lroundf(a + (b - a) * k) << shift;
  }
  return out;
}
uint32_t bot_dim(uint32_t colour, float k) { return bot_mix(0, colour, k); }
uint32_t bot_warmth(float kelvin) {
  float t = bot_clamp(kelvin, 1000, 15000) / 100;
  float r = t <= 66 ? 255 : 329.7f * powf(t - 60, -0.1332f);
  float g = t <= 66 ? 99.47f * logf(t) - 161.12f : 288.12f * powf(t - 60, -0.0755f);
  float b = t >= 66 ? 255 : t <= 19 ? 0 : 138.52f * logf(t - 10) - 305.04f;
  return bot_rgb((int)r, (int)g, (int)b);
}
uint32_t bot_colour(const char* name) {
  static const struct { const char* name; uint32_t rgb; } known[] = {
      {"red", 0xff3b30}, {"orange", 0xff9500}, {"amber", 0xffb000}, {"yellow", 0xffd60a}, {"lime", 0xa4e400},
      {"green", 0x30d158}, {"mint", 0x66e0c0}, {"teal", 0x1fb5a8}, {"cyan", 0x32d7ff}, {"blue", 0x0a6cff},
      {"indigo", 0x4b3fff}, {"purple", 0xa040f0}, {"magenta", 0xff2fd0}, {"pink", 0xff6fa8}, {"brown", 0x8a5a34},
      {"gold", 0xe8b030}, {"white", 0xffffff}, {"cream", 0xf5f4ef}, {"grey", 0x808080}, {"gray", 0x808080}, {"black", 0}};
  if (!name) return 0;
  while (isspace((unsigned char)*name)) name++;
  for (unsigned i = 0; i < sizeof known / sizeof *known; i++)
    if (!strcasecmp(name, known[i].name)) return known[i].rgb;
  if (*name == '#') name++;
  char* end;
  unsigned long v = strtoul(name, &end, 16);
  return end - name == 6 ? (uint32_t)v : 0;
}
float bot_light_along(int light) { return light < 0 ? 0 : (light < 6 ? light : 11 - (light > 11 ? 11 : light)) / 5.0f; }
float bot_light_round(int light) { return ((light % 12) + 12) % 12 / 12.0f; }
int bot_light_is_left(int light) { return light < 6; }
}
