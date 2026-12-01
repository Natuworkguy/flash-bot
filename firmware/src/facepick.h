// Face ID from its own menu: who to learn. Everyone it knows (to see them again, or more of them),
// or someone new (Flash asks their name aloud), and whether to take more angles.
#pragma once
#include <M5Unified.h>

namespace FacePick {
struct Choice {
  enum Kind { None, Cancel, Person, New } kind = None;
  String name;  // Person: who
  bool owner = false;
  bool more = false;
};

bool active();
void open();
void close();
// Who it knows, from the computer ("face-people": its JSON).
void people(const char* json);
bool hasOwner();
// Each frame while open: reads the touch and draws into CANVAS, which the caller then shows.
Choice update(M5Canvas& canvas, const m5::touch_detail_t& touch, float now, uint16_t accent);
}  // namespace FacePick
