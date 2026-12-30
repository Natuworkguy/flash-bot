// Notes and sounds worked out as samples (flashbot/sound.h): nothing of the robot in it, so it is tested on a computer.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "../../include/flashbot/sound.h"

namespace Synth {
constexpr int RATE = BOT_SOUND_RATE;
constexpr float LONGEST = 40;  // seconds
// "A4", "F#3", "Bb5" (OCTAVE when it has none, and set to what it had) in half tones over C-1, or -1.
int noteOf(const char*& at, int& octave);
float hertz(float note);
// How many samples NOTES last, 0 when there are none.
size_t length(const char* notes, const bot_instrument& as);
// Those samples, added into MIX (LENGTH of them, zeroed). False when GOON, asked after each note, said to stop.
bool play(const char* notes, const bot_instrument& as, int16_t* mix, size_t length, bool (*goOn)());
// One sound from FROM to TO hertz.
void sound(const bot_instrument& as, float from, float to, float seconds, int16_t* mix, size_t length, size_t at = 0);
size_t soundLength(const bot_instrument& as, float seconds);
bot_instrument instrument(const char* name);
// One of its effects, as sounds one after another: how many samples, and into MIX.
size_t effect(const char* name, int16_t* mix, size_t room);
}  // namespace Synth
