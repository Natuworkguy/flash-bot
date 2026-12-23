// Behaviors of your own, written in C against flashbot.h: built into the firmware by firmware/behaviors.py from
// ~/.flash/bot-behaviors, and run here, each on a task of its own beside the main loop. They never touch the robot's
// parts themselves: what they ask for waits in a line the main loop works through (next()), and what they can know is
// a copy the main loop leaves for them (senses()). One that crashes the robot, or never waits, is turned off until
// its code changes or it is turned on again; the rest carry on.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

#include "../include/behavior_table.h"

namespace Behaviors {
// What a behavior can know, copied once a frame.
struct Senses {
  bot_state state = BOT_IDLE;
  bool talking = false, touched = false, sees = false, charging = false, held = false;
  float right = 0, up = 0;       // where the face it sees is, degrees
  float x = 0, y = 0, z = 1;     // g
  int light = 0, battery = -1, hour = -1, minute = 0;
  char who[64] = "";             // who it knows is in view: "Nathan, Sam"
};

// One thing a behavior asked for.
struct Ask {
  enum What { Face, Look, Home, Lights, Say, Beep, Tune, Show, Picture, Flash, Press, Wake, Sleep } what;
  String a, b;
  float x = 0, y = 0;
  uint32_t n = 0;
};

// Before the camera starts (it can write to the robot's flash). CRASHED: the task the robot just crashed in, or "";
// QUICK: it crashed again and again soon after starting, whatever in, so none run this time.
void begin(const char* crashed, bool quick);
// Which are switched off: "wave,party" (the "behaviors_off" setting).
void switchedOff(const String& list);
// Turned on again from the page: forgiven a crash, or a stop.
void forgive(const char* id);

void senses(const Senses& now);
bool next(Ask& out);
// Each frame: starts and stops them, and stops one that never waits.
void tick();

// Things that happen, told to every behavior that wants to know.
void touched(bot_touch how);
void state(bot_state now, bot_state before);
void person(const char* name, bool here);
void heard(const String& words);
void card(const String& name);
void news(const String& title, const String& text);
// Run one by its id: false when it isn't here, is off, or has no on_run.
bool run(const char* id, const String& words);

int count();
// True once after any of them starts, stops or logs: worth telling the page.
bool changed();
// How each is, for the page: a list of {id, state ("on", "off", "stopped"), why, log}, within what a signal holds.
void describe(JsonArray list);
}  // namespace Behaviors
