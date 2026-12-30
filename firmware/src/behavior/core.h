// What flashbot.h's functions are made with (behaviors.cpp): which behavior is calling, never cutting one off in the
// middle of one, and getting things done on the main loop, whose parts these are.
#pragma once
#include <type_traits>
#include <utility>

#include "../behaviors.h"

namespace Behaviors {
struct One;
constexpr int MOST_BUILT = 24;  // as in behaviors.py

// Around each bot_ function: inside it the behavior is never cut off, and leaving it, one asked to stop does.
// (No String or lock may be alive where it leaves: longjmp skips their endings.)
One* stepIn();
void stepOut(One* one);
// Which behavior is calling: its place in the table, or -1 (another task).
int mine();
const bot_behavior* behaviorAt(int which);
// This one asked to stop, and what it waits in should end soon.
bool leaving();
// It is waiting, and not stuck.
void waiting();

// F, as a bot_ function: its own things ended before it may leave.
template <class F>
auto inside(F&& f) -> typename std::enable_if<!std::is_void<decltype(f())>::value, decltype(f())>::type {
  One* one = stepIn();
  auto answer = f();
  stepOut(one);
  return answer;
}
template <class F>
auto inside(F&& f) -> typename std::enable_if<std::is_void<decltype(f())>::value>::type {
  One* one = stepIn();
  f();
  stepOut(one);
}

// F on the main loop, between its steps; waits for it. (On the main loop already, at once.)
void onLoop(void (*f)(void*), void* with);
template <class F>
void onLoop(F&& f) {
  using Plain = typename std::remove_reference<F>::type;
  onLoop([](void* with) { (*static_cast<Plain*>(with))(); }, (void*)&f);
}
// Someone's own code on the main loop: watched, so one that hangs or crashes there is known by name as it restarts.
void theirsOnLoop(int which, void (*f)(void*), void* with);

// What it asked for, unless the robot is kept asleep.
int asking(Ask::What what, const char* a = "", const char* b = "", float x = 0, float y = 0, uint32_t n = 0);
Senses now();
bool held();
int lightsBrightness();  // of the one calling, 0..100

// Told to one behavior, or (-1) to all but EXCEPT.
void tellMessage(int to, int except, const char* from, const String& text);
int indexOf(const char* id);
bool running(int which);
void pauseOne(int which, bool on);   // off until the robot restarts, or on again
void optionChanged(int which, const String& name);
void bluetoothSeen(const char* name, const char* address, int strength);
void bluetoothWords(const char* words);

// Parts that belong to one behavior (its screen, its sounds...): F(which) on the main loop once it is over.
void onGone(void (*f)(int which));
// F(which) on the behavior's own task, every turn of it, a few hundred times a second: false once it asked to stop.
void eachTurn(void (*f)(int which, const bot_behavior* its));
// From an eachTurn: around a call of one of the behavior's hooks.
void callBegins();
void callEnds();
template <class F>
void call(F&& f) {
  callBegins();
  f();
  callEnds();
}
}  // namespace Behaviors
