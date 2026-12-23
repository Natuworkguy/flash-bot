// The behaviors built into the firmware: the list behaviors.py makes, and src/behaviors.cpp runs.
#pragma once
#include "flashbot.h"

extern "C" {
// One behavior built in: made by behaviors.py. A function it doesn't have is nullptr.
struct bot_behavior {
  const char* id;     // its file's name, without .c
  const char* about;  // the comment at its top
  uint32_t code;      // of its text: a changed behavior is a new one
  void (*start)(void);
  void (*tick)(float);
  void (*touch)(bot_touch);
  void (*state)(bot_state, bot_state);
  void (*person)(const char*, int);
  void (*heard)(const char*);
  void (*card)(const char*);
  void (*news)(const char*, const char*);
  void (*run)(const char*);
};
extern const bot_behavior bot_behaviors[];
extern const int bot_behavior_count;
}
