// A timer or alarm of Flash's ringing: its own screen, with the name and Stop and Snooze. Flash's
// "clock" event says what rings, on every device at once; stopping it here stops it everywhere,
// and stopped anywhere else it stops here.
#pragma once
#include <M5Unified.h>

namespace Ring {
// What Flash says rings now: the first one (ID, TITLE, KIND "timer" or "alarm"), and how many in
// all. COUNT 0: nothing of Flash's rings any more.
void heard(const String& id, const String& title, const String& kind, int count);
bool active();
// A touch on its screen: true when it was for it.
bool touch(const m5::touch_detail_t& t);
// Quieted here some other way (a pat or a tap on its body): it stops in Flash too.
void quieted();
void draw(M5Canvas& c, uint16_t accent, float now);
}  // namespace Ring
