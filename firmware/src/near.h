// How near something is to its face, and how light the room is: the CoreS3's LTR-553 beside the screen (0x23). Read
// only while something wants it; asleep otherwise.
#pragma once
#include <Arduino.h>

namespace Near {
// From the main loop: reads it ten times a second for a few seconds after WANT, then lets it sleep.
void tick(bool want);
int near();    // 0 far to 100 touching, -1 when it can't tell
float lux();   // -1 likewise
}  // namespace Near
