// What holding Flash Bot's screen opens: its time and battery along the top, two big buttons (talk to
// it, sleep) and six more. Sleep now, keep it asleep (or let
// it wake again), talk to it, send it to where you usually are, turn its screen off, restart it, or
// update it (the Flash Bot extension on the computer, then its own firmware, over Wi-Fi), or learn
// a face (Face ID; hidden when its "Hide Face ID in its menu" setting is on).
// (Setting it up again isn't here: that's holding its screen while it starts up.)
#pragma once
#include <M5Unified.h>

namespace Menu {
enum class Pick { None, Sleep, KeepAsleep, LetWake, Talk, Home, ScreenOff, Restart, Update, FaceId };

bool active();
void open();
void close();
// Whether the Face ID tile is there.
void faceId(bool shown);
// What its top line shows: BATTERY percent (-1: none), whether it is CHARGING, the TIME ("" if its
// clock isn't set) and whether it can reach Flash.
void info(int battery, bool charging, const String& time, bool online);
// Each frame while open: reads the touch and draws into CANVAS, which the caller then shows. KEPT:
// whether it is being kept asleep now (that tile lets it wake instead).
Pick update(M5Canvas& canvas, const m5::touch_detail_t& touch, float now, uint16_t accent, bool kept);
}  // namespace Menu
