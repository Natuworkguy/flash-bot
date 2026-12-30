// What the main loop does for behaviors each time round, past the runner itself (behaviors.h).
#pragma once
#include <M5Unified.h>

#include "../behaviors.h"
#include "../mood.h"

namespace Behaviors {
void beginParts();  // once, before begin()
// Every pass: their lights, sounds, senses, what they keep... T is seconds.
void partsTick(float t);
// Each frame, after its mood made P: the face and head they asked for. EXACT: the head goes right there.
void pose(Pose& p, float t, float dt, bool& exact);
// A touch of its screen, first: true when a behavior's screen took it (a long hold never is: it opens its menu).
bool touch(const m5::touch_detail_t& finger);
bool wholeScreen();            // one has all of the screen now
void lightsAsked(int who);     // its lights are WHO's now: given back when it ends
void optionsArrived(const String& json);  // the "behaviors_options" setting
void tellOptions();                       // the page is due to hear them all
bool nextOptions(JsonDocument& out);      // {id, options}: one's settings the page hasn't heard; false when none
void keepNow();                           // what they keep, written now: it is about to go off

// Its parts, each in a file of its own here.
void beginShow();
void beginMove();
void beginSounds();
void beginSenses();
void beginKeep();
void beginTalk();
void beginDirect();
void lightsTick();
void soundsTick();
void sensesTick();
void keepTick();
void posed(Pose& p, float t);
void moveHead(Pose& p, float t, bool& exact);
void endPath();        // asked to look somewhere the plain way: a path under way is over
bool headOnItsWay();
}  // namespace Behaviors
