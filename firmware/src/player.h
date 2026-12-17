// What Flash plays on it, on its screen: the song, who made it, how far in, and its controls
// (previous, play or pause, next, quieter, louder, talk, put away). Presses go back to Flash, which
// plays it; the screen follows what Flash says.
#pragma once
#include <ArduinoJson.h>
#include <M5Unified.h>

namespace Player {
void begin();
// Flash sent a song ("music") or what changed ("music-state"): DATA as it came.
void song(JsonDocument& data);
void state(JsonDocument& data);
// Something plays, and its screen wasn't put away. TALKING: listening or speaking, its face shows.
bool showing(bool talking);
// Put away, while a song plays: a tap on its face brings it back.
bool away();
void show();
// A touch, if it was for the player (true: nothing else gets it). TALK is set when the mic was pressed.
bool touch(const m5::touch_detail_t& t, bool& talk);
// Every frame: the robot's sound started (STARTED_MS, millis) tells Flash where it really is.
void tick(uint32_t startedMs);
void draw(M5Canvas& c, uint16_t accent);
// A line of Flash's voice mode under the song ("Voice paused for music"), or none.
void setVoiceNote(const String& text);
}  // namespace Player
