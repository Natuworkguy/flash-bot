// How its screen looks as a whole: corners that look rounded (the pixels outside a rounded
// rectangle drawn black, softly at the curve), and a black background in place of its usual
// dark grey. Both are settings on the Flash Bot page, kept on the robot too so it starts with them.
#pragma once
#include <M5Unified.h>

namespace Screen {
constexpr int MOST_ROUND = 60;  // the largest corner, in pixels

void begin();                    // the last look it was given, from its own memory
void corners(int radius);        // 0 is square
void black(bool on);
int corners();
bool black();
// The background its own screens (face, cards, updates) draw on: dark grey, or black.
uint16_t bg();
// CANVAS on the screen, its corners rounded off first.
void present(M5Canvas& canvas);
}  // namespace Screen
