// Its battery and how much it draws: the level and charging from the CoreS3's power chip, and the
// current and voltage on the StackChan base's battery line from its INA226 (0x41, a 10 milliohm
// shunt). Read every couple of seconds from the main loop.
#pragma once
#include <Arduino.h>

namespace Battery {
void begin();
// Reads it again (cheap: call every frame, it reads only every couple of seconds).
void tick();
// 0..100, or -1 when it can't tell.
int level();
bool charging();
// The base's battery line: amps drawn (smoothed) and volts, or -1 when its monitor isn't there.
float amps();
float volts();
bool hasMonitor();
}  // namespace Battery
