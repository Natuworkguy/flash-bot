// Setting Flash Bot up on its own screen, with no phone: tap your Wi-Fi, type its password on
// the screen's keyboard, and it finds Flash on that Wi-Fi by itself (Flash says where it is
// while a code is open in Flash Bot, in Flash's sidebar); then type the code.
#pragma once
#include <M5Unified.h>

namespace Onboard {
// SIGNED_OUT: Flash signed it out, so its Wi-Fi and Flash's address are kept and only a new
// code is needed.
void begin(M5Canvas& canvas, uint16_t accent, bool signedOut);
// Over and over while it waits to be set up: reads the screen and draws.
void tick();
}  // namespace Onboard
