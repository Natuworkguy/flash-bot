#include "mood.h"

#include "config.h"

#include <math.h>

static float wobble(float t, float seed) { return sinf(t * 0.37f + seed) * 0.6f + sinf(t * 0.91f + seed * 2.1f) * 0.4f; }

Mood::Mood(float now) : since_(now), lastActive_(now), nextBlink_(now + 2.5f) {}

void Mood::to(State s, float now, bool active) {
  // Woken soon after it gave up looking for you: no looking again for a while, or it would look,
  // give up, doze and wake round and round.
  if (state_ == State::Sleep && s != State::Sleep && now - gaveUpAt_ < 300)
    searchFrom_ = fmaxf(searchFrom_, now + 120);
  if (state_ == State::Sleep && s != State::Sleep && s != State::Alert) {
    wokeBy_ = why_[0] ? why_ : "something";
    wokeAt_ = now;
  }
  why_ = "";
  // Anything but Flash's own work waking it (you did): it may look for you again.
  if (s == State::Listening || s == State::Happy) workWoke_ = false;
  state_ = s;
  since_ = now;
  if (active) lastActive_ = now;
}

// Your wake word: straight to listening, even from asleep. It is listening from that moment,
// so it shows it then (its dot), instead of stretching first.
// A wake that comes to nothing (a word that only sounded like its name) does not keep it up:
// what you say after it does.
void Mood::wake(float now) {
  if (held_) return;
  why_ = "its wake word";
  workWoke_ = false;
  voice_ = true;
  // Woken by name: it turns to where you usually are.
  lookYaw_ = homeYaw_;
  lookPitch_ = homePitch_;
  to(State::Listening, now, false);
}

void Mood::hold(bool on, float now) {
  if (on == held_) return;
  held_ = on;
  voice_ = false;
  showing_ = false;
  if (on) {
    to(State::Sleep, now, false);
    return;
  }
  to(State::Waking, now);
  after_ = State::Idle;
}

void Mood::touch(float now) {
  if (held_) return;
  why_ = "a pat or a tap";
  workWoke_ = false;
  if (state_ == State::Sleep) {
    to(State::Waking, now);
    after_ = State::Idle;
    return;
  }
  to(State::Happy, now);
  after_ = State::Idle;
}

void Mood::heard(float now) { to(State::Thinking, now); }

void Mood::speaking(float level, float now) {
  if (state_ != State::Speaking) to(State::Speaking, now);
  level_ = constrain(level, 0.0f, 1.0f);
  lastActive_ = now;
}

void Mood::spoke(float now) {
  level_ = 0;
  to(State::Happy, now);
  after_ = voice_ ? State::Listening : State::Idle;
}

void Mood::gaveUp(float now) {
  voice_ = false;
  to(State::Idle, now, false);
}

void Mood::dismissed(float now) {
  voice_ = false;
  to(State::Idle, now, false);
}

void Mood::voiceOff(float now) {
  voice_ = false;
  to(State::Happy, now);
  after_ = State::Idle;
}

void Mood::flashBusy(const String& chat, const String& title, bool busy, bool mine, float now) {
  bool was = busy_.count(chat) > 0;
  if (busy) busy_[chat] = title.length() ? title : String("a chat");
  else busy_.erase(chat);
  // Flash starting on something (a new chat as well): it wakes for it and stays up until it is
  // done, rather than dozing back off after the card. Not when kept asleep from the Flash Bot page.
  if (busy && !held_) {
    lastActive_ = now;
    if (state_ == State::Sleep) {
      why_ = "Flash starting work";
      to(State::Waking, now);
      after_ = State::Idle;
      workWoke_ = true;
    }
  }
  if (!busy && was && busy_.empty()) workDoneAt_ = now;
  if (mine) return;
  if (busy && !was) status({"status", "Working on it", title}, now);
  if (!busy && was) status({"done", "Done", title}, now);
}

void Mood::status(const Card& card, float now) {
  cards_.push_back(card);
  if (cards_.size() > 8) cards_.pop_front();
}

void Mood::answered(const String& id, float now) {
  if (!id.length()) return;
  for (auto it = cards_.begin(); it != cards_.end();) it = it->askId == id ? cards_.erase(it) : it + 1;
  if (showing_ && card_.askId == id) cardUntil_ = now;
}

void Mood::steer(float yaw, float pitch, float now) {
  if (held_) return;
  steerYaw_ = constrain(yaw, -YAW_LIMIT, YAW_LIMIT);
  steerPitch_ = constrain(pitch, -45.0f, 90.0f);  // the head keeps it within what it can do
  steerUntil_ = now + 4;
  lastActive_ = now;
  workWoke_ = false;
  if (state_ == State::Sleep) {
    why_ = "being pointed from Flash";
    to(State::Waking, now);
    after_ = State::Idle;
  }
}

// Looking for you, a step at a time, as a person would: a glance one way, the other, a peek up,
// a puzzled squint, then a sleepy droop as it gives up. Each step's place is from where you
// usually are (its home); the eyes get there a moment before the head.
namespace {
struct Look {
  float at, yaw, pitch;
  Eyes eyes;
  Mouth mouth;
};
const Look SEARCH[] = {
    {0.0f, 0, 0, Eyes::Open, Mouth::Smile},     {1.0f, 24, 2, Eyes::Open, Mouth::Smile},
    {3.2f, -24, 5, Eyes::Open, Mouth::Smile},   {5.6f, 0, 20, Eyes::Wide, Mouth::O},
    {7.2f, 14, -2, Eyes::Squint, Mouth::Hmm},
    // A look over its shoulder: it turns most of the way round, in case you're behind it.
    {8.8f, 120, 6, Eyes::Wide, Mouth::O},       {10.6f, -12, 9, Eyes::Open, Mouth::Hmm},
    {12.4f, 0, 0, Eyes::Open, Mouth::Smile},    {13.4f, 0, -4, Eyes::Sleepy, Mouth::Smile},
};
constexpr int STEPS = sizeof SEARCH / sizeof SEARCH[0];
}  // namespace

bool Mood::searching(float lost, Pose& p) const {
  float t = lost - Times::SearchFrom;
  if (t < 0 || t > Times::SearchFor - Times::SearchFrom) return false;
  int i = 0;
  while (i + 1 < STEPS && t >= SEARCH[i + 1].at) i++;
  const Look& now = SEARCH[i];
  // The eyes lead: in the last moment of a step they are already on the next place.
  const Look& eyesOn = i + 1 < STEPS && SEARCH[i + 1].at - t < 0.35f ? SEARCH[i + 1] : now;
  p.yaw = constrain(homeYaw_ + now.yaw, -YAW_LIMIT, YAW_LIMIT);
  p.pitch = homePitch_ + now.pitch + sinf(t * 5) * 0.8f;  // a little bob, looking
  p.gazeX = constrain(eyesOn.yaw / 30.0f, -0.8f, 0.8f);
  p.gazeY = constrain(-eyesOn.pitch / 25.0f, -0.7f, 0.5f);
  p.eyes = now.eyes;
  p.mouth = now.mouth;
  return true;
}

void Mood::goHome(float now) {
  steerUntil_ = 0;
  emoteAt_ = -1;
  lookYaw_ = homeYaw_;
  lookPitch_ = homePitch_;
  lastActive_ = now;
}

void Mood::setHome(float yaw, float pitch) {
  homeYaw_ = constrain(yaw, -YAW_LIMIT, YAW_LIMIT);
  homePitch_ = constrain(pitch, -10.0f, 60.0f);
}

bool (*Mood::teach)(const String&, float, float) = nullptr;

void Mood::emote(const String& name, float now, float seconds) {
  if (held_ || (teach && teach(name, seconds, now))) return;
  customAt_ = -1;  // a face asked for ends an emote of Flash's that is playing
  emoteFor_ = constrain(seconds, 0.0f, 30.0f);
  // Pointed somewhere when asked: it stays pointed there until the gesture is done, rather than
  // dropping back to rest halfway through it.
  if (now < steerUntil_) steerUntil_ = fmaxf(steerUntil_, now + fmaxf(3, emoteFor_ + 1));
  if (state_ == State::Sleep) to(State::Idle, now);
  lastActive_ = now;
  if (name == "happy") {
    to(State::Happy, now);
    after_ = State::Idle;
    return;
  }
  emote_ = name;
  emoteAt_ = now;
}

void Mood::play(const EmoteStep* steps, int n, float now) {
  if (held_ || n <= 0) return;
  customN_ = 0;
  float total = 0;
  for (int i = 0; i < n && customN_ < MaxEmoteSteps && total < 30; i++) {
    custom_[customN_] = steps[i];
    custom_[customN_].seconds = constrain(steps[i].seconds, 0.1f, 30 - total);
    total += custom_[customN_++].seconds;
  }
  customAt_ = now;
  emoteAt_ = -1;
  if (now < steerUntil_) steerUntil_ = fmaxf(steerUntil_, now + total + 1);
  if (state_ == State::Sleep) to(State::Idle, now);
  lastActive_ = now;
}

int Mood::playing(float now) const {
  if (customAt_ < 0 || now < customAt_) return -1;
  float at = customAt_;
  for (int i = 0; i < customN_; i++) {
    at += custom_[i].seconds;
    if (now < at) return i;
  }
  return -1;
}

void Mood::sees(bool seen, float yaw, float pitch, float x, float y) {
  if (seen != seen_) {
    float at = millis() / 1000.0f;
    // Found you while looking for you: a happy "there you are".
    if (seen && state_ == State::Idle && at - fmaxf(fmaxf(since_, seenSince_), searchFrom_) > Times::SearchFrom + 0.8f)
      foundYou_ = true;
    seenSince_ = at;
  }
  seen_ = seen;
  if (!seen) return;  // lost you: it keeps looking where you were
  lookYaw_ = yaw;
  lookPitch_ = pitch;
  faceX_ = x;
  faceY_ = y;
}

Pose Mood::tick(float now) {
  float age = now - since_;
  if (held_) cards_.clear();  // kept asleep: Flash's news waits for nobody
  // Focusing, only a question from Flash comes through; the rest wait their turn.
  auto next = cards_.begin();
  if (focus_) while (next != cards_.end() && !next->askId.length() && !next->through) ++next;
  if (!showing_ && next != cards_.end() && state_ != State::Listening && state_ != State::Speaking) {
    card_ = *next;
    cards_.erase(next);
    showing_ = true;
    // A question it can answer stays up a while longer: Flash is waiting on it.
    float longest = card_.askId.length() ? Times::Ask * 4 : card_.kind == "ask" ? Times::Ask
                    : card_.kind == "status" ? Times::Glance + 2 : Times::Card;
    cardUntil_ = now + longest;
    cardAt_ = now;
    if (state_ != State::Alert) {
      after_ = state_ == State::Sleep && busy_.empty() ? State::Sleep
               : state_ == State::Thinking ? State::Thinking : State::Idle;
      to(State::Alert, now, false);
    }
  }
  if (state_ == State::Alert && now >= cardUntil_) {
    showing_ = false;
    if (!cards_.empty() && !focus_) return tick(now);
    to(after_, now, false);
  }
  if (state_ == State::Waking && age >= Times::Yawn) to(after_, now);
  if (state_ == State::Happy && age >= Times::Happy) to(after_, now);
  if (state_ == State::Listening && age >= Times::Listen) {
    voice_ = false;
    to(State::Idle, now);
  }
  // Woken only for Flash's work, and the work is done: straight back to sleep, no looking for you.
  if (workWoke_ && busy_.empty() && state_ == State::Idle && !seen_ && now - workDoneAt_ > 3 && !held_) {
    workWoke_ = false;
    to(State::Sleep, now, false);
  }
  if (seen_) workWoke_ = false;  // you're there after all
  if (foundYou_) {
    foundYou_ = false;
    if (state_ == State::Idle) {
      to(State::Happy, now);
      after_ = State::Idle;
    }
  }
  // Looked for you and you aren't there: it dozes off, if it may (not while Flash works, not
  // with sleep set to never); else it rests where you usually are and looks again in a while.
  if (state_ == State::Idle && canSee_ && !seen_ && !held_ && !workWoke_ && now >= steerUntil_ && emoteAt_ < 0 &&
      now - fmaxf(fmaxf(since_, seenSince_), searchFrom_) > Times::SearchFor) {
    if (busy_.empty() && sleepAfter_ > 0) {
      gaveUpAt_ = now;
      to(State::Sleep, now, false);
    }
    else searchFrom_ = now + Times::SearchAgain;
  }
  // Never off to sleep while Flash is working on something: it would look asleep on the job.
  float dozeAfter = night_ && sleepAfter_ > 0 ? fminf(sleepAfter_, 60) : sleepAfter_;
  if (state_ == State::Idle && busy_.empty() && dozeAfter > 0 && now - lastActive_ >= dozeAfter) to(State::Sleep, now, false);
  return pose(now);
}

Pose Mood::pose(float now) {
  State s = state_;
  float age = now - since_;
  if (s != State::Sleep && now >= nextBlink_) {
    blinkAt_ = now;
    nextBlink_ = now + 2.5f + fmodf(now * 7.13f, 3.5f);
  }
  bool blinking = blinkAt_ >= 0 && now - blinkAt_ < 0.14f;
  Pose p{};
  p.state = s;
  p.eyes = Eyes::Open;
  p.mouth = Mouth::Smile;
  switch (s) {
    case State::Sleep:
      p.eyes = Eyes::Closed;
      p.mouth = Mouth::Sleep;
      // Only a little nod down: tipped far, the head can press on its base, and a servo pushing
      // against something draws enough to make the power dip and the robot restart.
      p.pitch = -5;
      break;
    case State::Waking: {
      bool early = age < Times::Yawn * 0.6f;
      p.eyes = early ? Eyes::Sleepy : Eyes::Open;
      p.mouth = early ? Mouth::Yawn : Mouth::Smile;
      // Waking, it lifts its head to where you usually are.
      {
        float k = fminf(1, age / Times::Yawn);
        p.yaw = homeYaw_ * k;
        p.pitch = -5 + (homePitch_ + 5) * k;
      }
      break;
    }
    case State::Listening:
    case State::Speaking:
      // Looking at you: the head turns to where you are, the eyes get there first.
      p.yaw = lookYaw_;
      p.pitch = lookPitch_;
      // Nobody in sight for a moment: first where you usually are, then it looks about for you
      // around there, up as well as round.
      if (!seen_ && s == State::Listening && now - fmaxf(since_, seenSince_) > 1.5f) {
        float lost = now - fmaxf(since_, seenSince_);
        if (!canSee_ || !searching(fminf(lost, Times::SearchFrom + 10.7f), p)) {
          p.yaw = homeYaw_;
          p.pitch = homePitch_;
          p.gazeY = -0.2f;
        }
        if (p.eyes == Eyes::Sleepy) p.eyes = Eyes::Open;  // listening: never sleepy
      }
      if (seen_) {
        p.gazeX = faceX_;
        p.gazeY = faceY_;
      }
      p.eyes = Eyes::Wide;
      p.mouth = s == State::Speaking ? Mouth::Talk : Mouth::Listen;
      break;
    case State::Thinking:
      p.gazeX = 0.55f;
      p.gazeY = -0.55f;
      p.mouth = Mouth::Hmm;
      p.yaw = 6;
      p.pitch = 4 + sinf(now * 2) * 1.5f;
      break;
    case State::Alert:
      p.gazeY = -0.35f;
      p.eyes = showing_ && card_.kind == "done" ? Eyes::Happy : Eyes::Wide;
      p.mouth = showing_ && card_.kind == "ask" ? Mouth::O : Mouth::Smile;
      p.pitch = 14 + (age < 0.35f ? sinf(age / 0.35f * PI) * 6 : 0);
      break;
    case State::Happy:
      p.eyes = Eyes::Happy;
      p.mouth = Mouth::Grin;
      p.yaw = sinf(age * 12) * 8 * fmaxf(0, 1 - age / Times::Happy);
      break;
    default:  // Idle: it looks at you while it can see you; otherwise its eyes drift, head still
      if (seen_) {
        p.gazeX = faceX_;
        p.gazeY = faceY_;
        p.yaw = lookYaw_;
        p.pitch = lookPitch_;
        break;
      }
      // Not seeing anyone: back to where you usually are, and if you aren't there, it looks
      // about for you (tick gives up when the search is over).
      lookPitch_ += (homePitch_ - lookPitch_) * 0.02f;
      lookYaw_ += (homeYaw_ - lookYaw_) * 0.02f;
      if (canSee_ && !workWoke_ && searching(now - fmaxf(fmaxf(since_, seenSince_), searchFrom_), p)) break;
      p.gazeX = wobble(now * 0.6f, 1) * 0.5f;
      p.gazeY = wobble(now * 0.5f, 4) * 0.25f;
      // The head holds still, so its servos can let go and stay quiet; the eyes do the drifting.
      p.yaw = lookYaw_;
      p.pitch = lookPitch_;
  }
  // Pointed by hand: the head goes there, the eyes lead it.
  if (s != State::Sleep && now < steerUntil_) {
    p.yaw = steerYaw_;
    p.pitch = steerPitch_;
    p.gazeX = constrain(steerYaw_ / 40, -1.0f, 1.0f);
    p.gazeY = -steerPitch_ / 20;
  }
  // A face or a gesture asked for from the page, for a moment.
  if (s != State::Sleep && emoteAt_ >= 0) {
    float e = now - emoteAt_;
    if (emote_ == "surprised" && e < 2) {
      p.eyes = Eyes::Wide;
      p.mouth = Mouth::O;
      p.pitch += 4;
    } else if (emote_ == "sleepy" && e < 2.5f) {
      p.eyes = Eyes::Sleepy;
      p.mouth = Mouth::Yawn;
    } else if (emote_ == "nod" && e < 1.4f) {
      // A nod dips down from a head held up a little: from low, the dip would meet the bottom of
      // its range and hardly show.
      p.pitch = fmaxf(p.pitch, 12) - fabsf(sinf(e * 9)) * 14 * (1 - e / 1.6f);
    } else if (emote_ == "shake" && e < 1.4f) {
      p.yaw += sinf(e * 14) * 14 * (1 - e / 1.4f);
      p.mouth = Mouth::Hmm;
    } else if (e < (emoteFor_ > 0 ? emoteFor_ : 3.5f) && emote_ == "sad") {
      p.eyes = Eyes::Sad;
      p.mouth = Mouth::Frown;
      p.pitch -= 8;
      p.gazeY = 0.5f;
    } else if (e < (emoteFor_ > 0 ? emoteFor_ : 3) && emote_ == "angry") {
      p.eyes = Eyes::Angry;
      p.mouth = Mouth::Frown;
      p.yaw += sinf(e * 30) * 1.5f * fmaxf(0, 1 - e);
    } else if (e < (emoteFor_ > 0 ? emoteFor_ : 3.5f) && emote_ == "love") {
      p.eyes = Eyes::Heart;
      p.mouth = Mouth::Grin;
      p.pitch += 3 + sinf(e * 3) * 2;
    } else if (e < (emoteFor_ > 0 ? emoteFor_ : 1.6f) && emote_ == "wink") {
      p.eyes = Eyes::Wink;
      p.mouth = Mouth::Grin;
      p.yaw += 4;
    } else if (e < (emoteFor_ > 0 ? emoteFor_ : 3) && emote_ == "confused") {
      p.eyes = Eyes::Squint;
      p.mouth = Mouth::Hmm;
      p.yaw += 6;
      p.pitch += 3;
    } else if (e < (emoteFor_ > 0 ? emoteFor_ : 2.8f) && emote_ == "dizzy") {
      // Shaken: spiral eyes, its head wobbling as it comes round.
      p.eyes = Eyes::Dizzy;
      p.mouth = Mouth::O;
      p.yaw += sinf(e * 7) * 9 * fmaxf(0, 1 - e / 2.8f);
      p.pitch += cosf(e * 7) * 4 * fmaxf(0, 1 - e / 2.8f);
    } else if (e < (emoteFor_ > 0 ? emoteFor_ : 2.5f) && emote_ == "excited") {
      p.eyes = Eyes::Happy;
      p.mouth = Mouth::Grin;
      p.pitch += fabsf(sinf(e * 9)) * 7;
    } else {
      emoteAt_ = -1;
    }
  }
  // An emote of Flash's: each step's face, its head easing from the last step's place to its own, with any
  // wobble and bob on top.
  int k = s != State::Sleep ? playing(now) : -1;
  if (k >= 0) {
    const EmoteStep& st = custom_[k];
    float start = customAt_;
    for (int i = 0; i < k; i++) start += custom_[i].seconds;
    float e = now - start, f = constrain(e / 0.3f, 0.0f, 1.0f);
    f = f * f * (3 - 2 * f);
    float fromYaw = k ? custom_[k - 1].yaw : 0, fromPitch = k ? custom_[k - 1].pitch : 0;
    p.yaw += fromYaw + (st.yaw - fromYaw) * f + st.wobble * sinf(e * st.hz * 2 * PI);
    p.pitch += fromPitch + (st.pitch - fromPitch) * f + st.bob * fabsf(sinf(e * st.hz * PI));
    if (st.eyes >= 0) p.eyes = Eyes(st.eyes);
    if (st.mouth >= 0) p.mouth = Mouth(st.mouth);
    if (st.gaze) {
      p.gazeX = st.gazeX;
      p.gazeY = st.gazeY;
    }
  }
  if (blinking && p.eyes != Eyes::Dizzy && (p.eyes == Eyes::Open || p.eyes == Eyes::Wide || p.eyes == Eyes::Sleepy) &&
      !(emoteAt_ >= 0 && emote_ == "surprised"))
    p.eyes = Eyes::Blink;
  p.level = level_;
  p.card = state_ == State::Alert && showing_ ? &card_ : nullptr;
  p.cardAge = p.card ? now - cardAt_ : 0;
  p.cardLeft = p.card ? constrain((cardUntil_ - now) / fmaxf(.1f, cardUntil_ - cardAt_), 0.0f, 1.0f) : 0;
  p.waiting = cards_.size();
  p.busy = busy_.size();
  p.voice = voice_ && s != State::Sleep;
  p.t = now;
  return p;
}
