// Its infrared: it learns the buttons of your remote controls (TV, lights, air conditioner...) and
// presses them for you, from Flash ("turn the TV off"), an NFC card, or the Flash Bot page. The
// StackChan body's IR transmitter is on GPIO 5, its receiver on GPIO 10.
//
// A learned button is kept as a small JSON object: {"p":"NEC","v":"20DF10EF","b":32} for a known
// protocol, {"p":"DAIKIN","s":"11DA27...","b":280} for an air conditioner's whole state, or
// {"r":[9000,4500,560,...]} (microseconds, mark first) for anything else.
#pragma once
#include <Arduino.h>
#include <M5Unified.h>

namespace Remote {
void begin();
// Listen for a button to be pressed at it, to keep as NAME, for up to SECONDS.
void learn(const String& name, float seconds = 20);
void cancel();
bool learning();
// Every frame while learning: true once a button was caught, with NAME and its code (JSON).
bool learned(String& name, String& code);
// Learning ended with nothing caught (shown a moment, then gone).
bool timedOut(String& name);
// Hear any remote pressed at it (a behavior wants to know): heard() is true once for each press, with its code as a
// line, "NEC 20DF10EF 32" (or "RAW 9000 4500 560..."), and as learned() has it.
void hear(bool on);
bool heard(String& line, String& code);
// A code as such a line, or on and off times in microseconds. False if it can't be read.
bool sendLine(const String& line);
bool sendTimes(const uint16_t* times, int n, int khz);
// Press a learned button: CODE as above. False if it can't be read.
bool send(const String& code);
// While learning: what to do, on its screen.
bool showing();
void draw(M5Canvas& canvas, uint16_t accent);
}  // namespace Remote
