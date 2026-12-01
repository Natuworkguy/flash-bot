// Flash Bot's ears and voice, on a task of their own: it listens for your
// wake word (Flash's listening model hears it, on your computer), then for
// what you say, sends that to Flash, and says Flash's reply aloud. The mic
// and speaker take turns, as they share one sound chip.
#pragma once
#include <Arduino.h>

namespace Voice {
enum class Heard { Nothing, Woke, Asked, GaveUp, Failed, Spoke, VoiceOff, Dismissed, SaidFor, SpeakFailed, Emote };

void begin();
// What happened since the last look (one thing at a time).
Heard next(String& said);
// Start listening for what you say now. FIRST: the first words after the wake word, where
// "never mind", "stop" and the like send it back to waiting, with nothing sent to Flash.
void listen(bool first = false);
// Say TEXT in Flash's voice. The mouth follows level(). A face cue in it, "[bot:love]", is not
// said: next() gives Emote with its name right at that point, between what comes before and after.
// (Each piece between cues is said on its own.)
void say(const String& text);
// A line of voice mode on the computer, said here instead (Flash Bot as its speaker). When it is
// done, next() gives SaidFor with ID, to tell the page.
void sayFor(const String& text, const String& id);
// TEXT to Flash as if you had said it (an NFC card's question): next() gives Asked, and the
// reply is said as any other.
void ask(const String& text);
// Stop what it is saying now.
void hush();
// Two short tones from its speaker, straight from the robot (no Flash, no voice model): whether the
// speaker itself works.
void beep();
// Rings (a timer or alarm going off) until stopRinging(), or a minute.
void ring();
// A little tune of its own: 0 a clatter, 1 a win, 2 a loss, 3 a dance
// (about 9.6 s), 4 a tick.
void tune(int which);
void stopRinging();
bool ringing();
// What happened the last time it spoke: "played 2.4 s at 24000 Hz", or why it couldn't.
String lastSpoke();
bool speaking();
float level();
// How loud you are while it listens to what you say, 0..1.
float hearing();
// Kept asleep: it stops sending what it hears to Flash for the wake word, until let go.
void hold(bool on);
// Whether it listens for its wake word at all (off when it's woken with a tap on its screen instead).
void wakeWord(bool on);
// How loud its speaker is, 0 to 100 (its Volume setting).
void volume(int percent);
}  // namespace Voice
