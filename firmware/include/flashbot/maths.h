/* flashbot/maths.h: small helpers for making things move well. */
#ifndef FLASHBOT_MATHS_H
#define FLASHBOT_MATHS_H
#include <math.h>
#include <stdint.h>

#include "head.h"
#ifdef __cplusplus
extern "C" {
#endif

static inline float bot_clamp(float value, float low, float high) { return value < low ? low : value > high ? high : value; }
/* From A to B, K of the way (0 to 1). */
static inline float bot_lerp(float a, float b, float k) { return a + (b - a) * k; }
/* VALUE between LOW and HIGH, as the same place between TO_LOW and TO_HIGH. */
static inline float bot_map(float value, float low, float high, float to_low, float to_high) {
  return to_low + (value - low) * (to_high - to_low) / (high - low);
}
/* Goes up and down as a wave, 0 to 1, once every SECONDS. */
static inline float bot_wave_at(float now, float seconds) { return 0.5f - 0.5f * cosf(now / seconds * 6.2831853f); }
/* VALUE a little nearer TARGET each time, the same whatever the frame rate: about there after SECONDS. */
static inline float bot_follow(float value, float target, float seconds, float frame) {
  return seconds <= 0 ? target : target + (value - target) * expf(-3 * frame / seconds);
}
float bot_ease_at(bot_ease how, float k);           /* how far along a move is, K of its time gone (0 to 1) */
float bot_noise(float x, float y);                  /* smooth randomness, -1 to 1: drifting, wandering, clouds */
/* A spring: call each frame, and VALUE goes to TARGET with a bounce. STIFF 100, DAMP 10 is lively. */
typedef struct { float value, speed; } bot_spring;
float bot_spring_to(bot_spring *spring, float target, float stiff, float damp, float frame);
/* The average of the last values, for a jumpy sensor: set COUNT to how many to keep (up to 16) and 0 the rest. */
typedef struct { float kept[16]; int count, next, have; } bot_average;
float bot_average_of(bot_average *of, float value);

#ifdef __cplusplus
}
#endif
#endif
