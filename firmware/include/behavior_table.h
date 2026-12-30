// The behaviors built into the firmware: the list behaviors.py makes, and src/behaviors.cpp runs.
#pragma once
#include "flashbot_direct.h"

extern "C" {
// What a behavior reaches for, as behaviors.py found in it. The first three wait for its owner's OK on the page.
enum : uint32_t { BOT_USES_CAMERA = 1, BOT_USES_MICROPHONE = 2, BOT_USES_NETWORK = 4, BOT_USES_DIRECT = 8,
                  BOT_USES_ASKED = BOT_USES_CAMERA | BOT_USES_MICROPHONE | BOT_USES_NETWORK };

// One behavior built in: made by behaviors.py, in the order of its HOOKS. A function it doesn't have is nullptr.
struct bot_behavior {
  const char* id;     // its file's name, without .c or .cpp
  const char* about;  // the comment at its top
  uint32_t code;      // of its text: a changed behavior is a new one
  uint32_t uses;      // BOT_USES_...
  const int* stack;   // BOT_STACK, or nullptr
  void (*ready)(void);  // what its C++ globals need done before anything else, once
  void (*start)(void);
  void (*stop)(void);
  void (*tick)(float);
  void (*minute)(int, int);
  void (*run)(const char*);
  void (*option)(const char*);
  void (*state)(bot_state, bot_state);
  void (*heard)(const char*);
  void (*said)(const char*);
  void (*face)(const char*);
  void (*news)(const char*, const char*);
  void (*song)(const char*);
  void (*message)(const char*, const char*);
  void (*touch)(bot_touch);
  void (*zone)(bot_zone, int);
  void (*finger)(bot_finger, int, int);
  void (*side)(bot_side, bot_side);
  void (*moved)(float, float);
  void (*near)(int);
  void (*battery)(int, int);
  void (*person)(const char*, int);
  void (*card)(const char*);
  void (*tag)(const char*, const char*, const char*);
  void (*remote)(const char*, const char*);
  void (*clap)(int);
  void (*loud)(float);
  void (*movement)(float, float, float);
  void (*draw)(float);
  void (*lights)(float, uint32_t*);
  void (*sound)(int16_t*, int);
  void (*packet)(const char*, const uint8_t*, int);
  void (*bluetooth)(const char*, const char*, int);
  void (*bluetooth_words)(const char*);
  void (*frame)(uint16_t*, int, int);
};
extern const bot_behavior bot_behaviors[];
extern const int bot_behavior_count;
}
