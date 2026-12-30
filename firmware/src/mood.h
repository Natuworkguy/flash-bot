// Flash Bot's moods, as in extension/mood.js: the same states, the same
// timings, the same pose for the same moment. Change one, change both.
#pragma once
#include <Arduino.h>
#include <deque>
#include <map>

enum class State { Sleep, Waking, Idle, Listening, Thinking, Speaking, Alert, Happy };
enum class Eyes { Open, Wide, Sleepy, Closed, Blink, Happy, Sad, Angry, Heart, Wink, Squint, Dizzy };
enum class Mouth { Smile, Talk, Listen, O, Yawn, Grin, Hmm, Sleep, Frown };

struct Card {
  String kind;   // "status", "done", "notify", "ask", "ping", "hello", "alarm", "warn"
  String title;
  String text;
  String askId;  // a question from Flash that can be answered here (Allow or Don't)
  bool through;  // shown even while focusing (a question always is); false unless set (brace-initialized cards zero it)
};

struct Pose {
  State state;
  Eyes eyes;
  Mouth mouth;
  float gazeX, gazeY;   // -1..1
  float level;          // how loud it is speaking (or, listening, how loud you are), 0..1
  float yaw, pitch;     // degrees for the head
  const Card* card;     // showing, or nullptr
  float cardAge;        // seconds it has been up (it slides in)
  float cardLeft;       // of its time, what is left, 1..0
  int waiting;          // more cards behind it
  int busy;             // chats Flash is working in
  bool voice;           // voice mode: it listens again after each reply
  float t;
};

// One step of an emote Flash made: a face, where the head goes (degrees, added to where it is), a wobble
// side to side and a bob up and down, for SECONDS. Eyes and mouth are -1 to leave them as they are.
struct EmoteStep {
  float seconds = 1;
  int8_t eyes = -1, mouth = -1;
  float yaw = 0, pitch = 0;
  bool gaze = false;
  float gazeX = 0, gazeY = 0;
  float wobble = 0, bob = 0, hz = 2;
};
constexpr int MaxEmoteSteps = 12;

namespace Times {
constexpr float SleepAfter = 5 * 60, Card = 7, Ask = 30, Listen = 8, Happy = 2.2f, Glance = 1.6f, Yawn = 1.4f;
// Nobody where you usually are: it looks about for you this long, then gives up (and, if it may,
// dozes off); kept from sleeping, it tries again after SearchAgain.
constexpr float SearchFrom = 1.5f, SearchFor = 16, SearchAgain = 60;
}

class Mood {
 public:
  explicit Mood(float now = 0);
  void wake(float now);
  void touch(float now);
  void heard(float now);
  void speaking(float level, float now);
  void spoke(float now);
  void gaveUp(float now);
  void voiceOff(float now);
  // Woken by mistake ("never mind" first): straight back to how it was, no smile, nothing said.
  void dismissed(float now);
  // How long with nothing from you before it falls asleep, in seconds; 0 never.
  void setSleepAfter(float seconds) { sleepAfter_ = seconds; }
  // Whether its camera is on: only then can it tell nobody is there, and look for you.
  void setCanSee(bool on) { canSee_ = on; }
  // Late at night (by its own clock): it nods off after a minute of quiet, whatever its setting.
  void setNight(bool on) { night_ = on; }
  bool voice() const { return voice_; }
  void flashBusy(const String& chat, const String& title, bool busy, bool mine, float now);
  void status(const Card& card, float now);
  // The question from Flash it shows now, to answer from here: its id, or "".
  String asking() const { return showing_ && state_ == State::Alert && card_.askId.length() ? card_.askId : String(); }
  // Answered (here or anywhere else): its card goes, and any copy of it waiting.
  void answered(const String& id, float now);
  // Focusing: Flash's news waits (a question from Flash still shows: it's waiting on you), and comes after.
  void setFocus(bool on) { focus_ = on; }
  bool focusing() const { return focus_; }
  // Your face: SEEN or not, where the head should point to face you (degrees), and where
  // you are in its view (-1..1), for the eyes, which get there before the head does.
  void sees(bool seen, float yaw = 0, float pitch = 0, float x = 0, float y = 0);
  void nap(float now) { to(State::Sleep, now, false); }
  // Up from sleep (asked from Flash): a stretch, then idle. Awake already, a happy wiggle.
  void rouse(float now) { touch(now); }
  // Kept asleep ("Keep it asleep" in Flash): asleep now, and nothing wakes it (no wake word, no
  // pat, no card) until let go, when it stretches and wakes.
  void hold(bool on, float now);
  bool held() const { return held_; }
  // Pointed by hand, from the Flash Bot page: the head goes to YAW, PITCH (degrees) and stays a
  // few seconds after the last nudge, then it goes back to its own looking.
  void steer(float yaw, float pitch, float now);
  // Where you usually are (degrees, as steer): it looks there first, as it wakes and when it
  // listens for you and can't see you.
  void setHome(float yaw, float pitch);
  // Back home: what it was pointed at or held a face for is over, and it rests where you usually are.
  void goHome(float now);
  float homeYaw() const { return homeYaw_; }
  float homePitch() const { return homePitch_; }
  // A face or a gesture, from the Flash Bot page: "happy", "surprised", "sleepy", "nod", "shake".
  // A face or gesture for a while: SECONDS, or as long as that one takes (0).
  void emote(const String& name, float now, float seconds = 0);
  // Asked first about each face by name: true when something else (a behavior that taught it one) makes it.
  static bool (*teach)(const String& name, float seconds, float now);
  // Not dozing off before this (seconds, as now).
  void stayAwake(float until) { lastActive_ = fmaxf(lastActive_, until - sleepAfter_); }
  // An emote Flash made: STEPS played one after another, each for its own seconds (30 at most in all).
  void play(const EmoteStep* steps, int n, float now);
  // The step of it playing now, or -1.
  int playing(float now) const;
  Pose tick(float now);
  State state() const { return state_; }
  // How long it has been in this state, seconds.
  float stateAge(float now) const { return now - since_; }
  // Played with (its menu open): awake, and not about to doze off.
  void poke(float now) {
    lastActive_ = now;
    if (state_ == State::Sleep) touch(now);
  }
  // What last woke it ("a pat or a tap", "Flash starting work"...), and when (seconds, as now).
  const char* wokeBy() const { return wokeBy_; }
  float wokeAt() const { return wokeAt_; }

 private:
  // ACTIVE: something you did, which puts off sleep. Flash's cards are not: they come and go
  // while it sleeps on.
  void to(State s, float now, bool active = true);
  Pose pose(float now);
  State state_ = State::Idle, after_ = State::Idle;
  float since_, lastActive_, cardUntil_ = 0, cardAt_ = 0, level_ = 0, nextBlink_, blinkAt_ = -1;
  std::deque<Card> cards_;
  bool focus_ = false;
  Card card_;
  bool showing_ = false;
  bool seen_ = false;
  bool voice_ = false;
  bool held_ = false;
  float sleepAfter_ = Times::SleepAfter;
  // Awake, it rests looking a little up: you sit above a desk robot, and it has to see you to
  // find you.
  float faceX_ = 0, faceY_ = 0, lookYaw_ = 0, lookPitch_ = 8;
  float homeYaw_ = 0, homePitch_ = 8;
  float seenSince_ = 0;
  bool canSee_ = false, foundYou_ = false, night_ = false;
  float searchFrom_ = 0, gaveUpAt_ = -1000;
  // Woken only because Flash started work: no looking for you, and back to sleep once it's done.
  bool workWoke_ = false;
  float workDoneAt_ = -1;
  const char* why_ = "";  // what is waking it, said just before it does
  const char* wokeBy_ = "";
  float wokeAt_ = -1;  // a search counts from here (after a pause, later than losing you)
  // Where it looks while looking for you, LOST seconds into the search; true while it is one.
  bool searching(float lost, Pose& p) const;
  float steerYaw_ = 0, steerPitch_ = 0, steerUntil_ = -1;
  String emote_;
  EmoteStep custom_[MaxEmoteSteps];
  int customN_ = 0;
  float customAt_ = -1;
  float emoteAt_ = -1, emoteFor_ = 0;
  std::map<String, String> busy_;
};
