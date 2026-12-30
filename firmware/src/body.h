// The StackChan body's own senses and lights, past its head's servos: the three-zone touch panel
// along the top of its head (a Si12T, front, middle and back), and its 12 RGB LEDs (two rows of six,
// left and right, driven by the PY32 chip in its base that also switches the servos' power).
#pragma once
#include <Arduino.h>

namespace Body {
enum class Touch { None, Tap, StrokeForward, StrokeBack, Hold };

// EXPANDER: the I2C address of the base's PY32 chip (Head::powerChip()), or 0 if there is none.
void begin(uint8_t expander);
bool hasTouch();
bool hasLights();
// Read the head's touch panel (a few times a second is plenty) and say what just happened.
Touch touch();
// Touched anywhere on top of its head right now.
bool touching();

// --- Lights ------------------------------------------------------------------------------
enum class Glow { Off, Solid, Breathe, Spin, Flash, Rainbow, Sweep, Progress, Each };
// What its lights show, until set otherwise (or for SECONDS, then back to the mood's own).
// SPEED: how fast it moves, 1 as usual, .25 a quarter as fast, up to 4 times as fast.
void show(Glow glow, uint32_t rgb, float seconds = 0, float speed = 1);
// Each light its own colour (0xRRGGBB), as show(): 0 to 5 the left row front to back, 6 to 11 the right back to front.
void showEach(const uint32_t colours[12], float seconds = 0);
// What they show now, before the brightness; how firmly each place on its head is touched (0 front, 1 middle, 2 back).
void showing(uint32_t out[12]);
int zone(int which);
// Left alone (a behavior has it): the lights, the touch panel.
void leaveLights(bool on);
void leaveTouch(bool on);
bool sendRaw(const uint16_t rgb565[12]);
// The mood's own lights, beneath whatever show() has set: changed every frame by the caller.
void mood(Glow glow, uint32_t rgb);
// How full a Progress glow is, 0..1: both rows fill from the front to the back, the last one lit fading.
void progress(float fraction);
// 0..100: how bright at most ("Lights" on the Flash Bot page); 0 is off.
void brightness(int percent);
// Each frame: works out the colours and sends them when they change.
void tick(float now);
}  // namespace Body
