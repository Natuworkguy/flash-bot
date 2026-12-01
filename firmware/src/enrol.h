// Learning someone's face from every side: while the computer does, the robot's screen shows a
// ring of eight (lit as each side is had), an arrow to the side to turn to next, and a dot that
// follows the head. Driven by the computer's "face-enrol" updates; gone a moment after they stop.
#pragma once
#include <M5Unified.h>

namespace Enrol {
// One update from the computer (its JSON).
void update(const char* json);
bool active();
// Tapped to stop: says so until the computer answers.
void stopping();
// Draws into CANVAS, which the caller then shows.
void draw(M5Canvas& canvas, uint16_t accent);
}  // namespace Enrol
