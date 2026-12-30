// Behaviors of your own, written in C or C++ against flashbot.h: built into the firmware by firmware/behaviors.py from
// ~/.flash/bot-behaviors, and run here, each on a task of its own beside the main loop. They never touch the robot's
// parts themselves: what they ask for waits in a line the main loop works through (next(), or a job, doJobs()), and
// what they can know is a copy the main loop leaves for them (senses()). One that crashes the robot, or never waits,
// is turned off until its code changes or it is turned on again; the rest carry on. This file is what the main loop
// uses; what flashbot.h's functions are made with is in behavior/core.h.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

#include "../include/behavior_table.h"

namespace Behaviors {
// What a behavior can know, copied about 20 times a second.
struct Senses {
  bot_state state = BOT_IDLE;
  float stateFor = 0;
  bool talking = false, touched = false, sees = false, charging = false, held = false, online = false;
  int busy = 0;
  float right = 0, up = 0;       // where the face it sees is, degrees
  float x = 0, y = 1, z = 0;     // g: right of its screen, up it, out of it
  float turnX = 0, turnY = 0, turnZ = 0;  // degrees a second
  float magX = 0, magY = 0, magZ = 0;     // microtesla
  bool hasMag = false;
  float shaking = 0;             // 0..1
  bot_side side = BOT_UPRIGHT;
  int zones[3] = {0, 0, 0};
  int fingerX = -1, fingerY = -1;
  int light = 0, battery = -1, hour = -1, minute = 0;
  int near = -1;
  float lux = -1, volts = -1, amps = -1;
  float headRight = 0, headUp = 0;
  bool headMoving = false;
  int neckC = -1, neckLoad = 0;
  uint32_t eyes = 0xf5f4ef;
  char who[64] = "";             // who it knows is in view: "Nathan, Sam"
};

// One thing a behavior asked for.
struct Ask {
  enum What { Face, Look, Home, Lights, Say, Beep, Tune, Show, Picture, Flash, Press, Wake, Sleep } what;
  String a, b;
  float x = 0, y = 0;
  uint32_t n = 0;
  int who = -1;  // which behavior, by its place in the table
};

// Before the camera starts (it can write to the robot's flash). CRASHED: the task the robot just crashed in, or "";
// CRASHES: how many times running it crashed soon after starting, whatever in: twice, and the ones with direct
// access don't run this time; three times, and none do.
void begin(const char* crashed, int crashes);
// The one whose code on the main loop (direct access) stopped the robot last time, by its id, or "".
const char* brokeLoop();
// Which are switched off: "wave,party" (the "behaviors_off" setting).
void switchedOff(const String& list);
// What its owner let each one use: "pong:camera+microphone,weather:network" (the "behaviors_allow" setting).
void allowed(const String& list);
// Turned on again from the page: forgiven a crash, or a stop.
void forgive(const char* id);

void senses(const Senses& now);
bool next(Ask& out);
// Each pass of the loop: what they need done here, a few milliseconds of it.
void doJobs();
// Each frame: starts and stops them, and stops one that never waits.
void tick();

// Things that happen, told to every behavior that wants to know.
void touched(bot_touch how);
void zone(bot_zone where, int firmly);
void finger(bot_finger what, int x, int y);
void side(bot_side now, bot_side before);
void moved(float right, float up);
void near(int how);
void battery(int percent, bool charging);
void minute(int hour, int minute);
void state(bot_state now, bot_state before);
void person(const char* name, bool here);
void heard(const String& words);
void said(const String& words);
void faced(const String& name);
void song(const String& title);
void card(const String& name);
void tag(const String& number, const String& kind, const String& words);
void remote(const String& name, const String& code);
void news(const String& title, const String& text);
// From another robot, to all of them.
void message(const char* from, const String& text);
// Run one by its id: false when it isn't here, is off, or has no on_run.
bool run(const char* id, const String& words);

int count();
// Whether any now running has that hook: work the robot needn't do otherwise.
bool any(size_t hook);
#define BOT_ANY(hook) Behaviors::any(offsetof(bot_behavior, hook))
// True once after any of them starts, stops or logs: worth telling the page.
bool changed();
// How each is, for the page: a list of {id, state ("on", "off", "stopped", "asks"), why, wants, log}, within what a
// signal holds.
void describe(JsonArray list);
}  // namespace Behaviors
