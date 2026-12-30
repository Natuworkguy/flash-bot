// flashbot/head.h: turning its head along paths of its own, and flashbot/maths.h.
#include <mutex>

#include "../config.h"
#include "../eyes.h"
#include "core.h"
#include "loop.h"
#include "robot.h"

using namespace Behaviors;

namespace {
constexpr int MOST = 64;
// The camera sees about this far either side of where the head points (degrees), as in main.cpp.
constexpr float VIEW_HALF_W = 28, VIEW_HALF_H = 21;

std::mutex lock;
bot_place_to_look places[MOST];
int total = 0, at = 0, times = 1, owner = -1;
float fromRight = 0, fromUp = 0, began = 0;
bool fresh = false, on = false;
float stayUntil = 0, freeUntil = 0, faceUntil = 0;
float faceRight = 0, faceUp = 0;
bool freed = false;
float secondsNow() { return millis() / 1000.0f; }

int path(const bot_place_to_look* to, int n, int round) {
  if (held() || n < 1) return 0;
  std::lock_guard<std::mutex> hold(lock);
  total = min(n, MOST);
  memcpy(places, to, total * sizeof *to);
  times = round;
  at = 0;
  fresh = on = true;
  faceUntil = freeUntil = 0;
  owner = mine();
  return 1;
}

void gone(int which) {
  std::lock_guard<std::mutex> hold(lock);
  if (owner != which) return;
  owner = -1;
  on = false;
  stayUntil = freeUntil = faceUntil = 0;
  Robot::head().speed(1);
  Robot::head().withinAll();
}
}  // namespace

namespace Behaviors {
void beginMove() { onGone(gone); }

// Where its head goes this frame, when a behavior moves it: true, and the pose's own is replaced.
void moveHead(Pose& p, float t, bool& exact) {
  std::lock_guard<std::mutex> hold(lock);
  Head& head = Robot::head();
  Mood& mood = Robot::mood();
  float s = secondsNow();
  if (s < freeUntil) {
    if (!freed) freed = true, head.relax(), head.leave(true);
    return;
  }
  if (freed) {
    freed = false;
    head.leave(false);
    int y = head.position(SERVO_YAW), q = head.position(SERVO_PITCH);
    if (y >= 0 && q >= 0) {
      mood.steer(head.yawOf(y), head.pitchOf(q), t);
      Behaviors::moved(head.yawOf(y), head.pitchOf(q));
    }
  }
  if (mood.held() || p.state == State::Sleep) {
    on = false;
    return;
  }
  if (on) {
    if (fresh) fresh = false, fromRight = head.yaw(), fromUp = head.pitch(), began = s;
    const bot_place_to_look& to = places[at];
    float k = to.seconds > 0 ? (s - began) / to.seconds : 1;
    float e = k >= 1 ? 1 : bot_ease_at(to.ease, k);
    p.yaw = fromRight + (to.right - fromRight) * e;
    p.pitch = fromUp + (to.up - fromUp) * e;
    exact = to.seconds > 0;
    mood.steer(p.yaw, p.pitch, t);
    if (k >= 1) {
      fromRight = to.right, fromUp = to.up, began = s;
      if (++at >= total) {
        at = 0;
        if (times == 1) on = false;
        else if (times > 1) times--;
      }
    }
    return;
  }
  if (s < faceUntil) {
    static uint32_t last = 0;
    float x, y;
    uint32_t age, frame;
    if (Camera::face(x, y, age, frame) && age < 1500 && frame != last) {
      last = frame;
      faceRight = head.yaw() + x * VIEW_HALF_W * .6f;
      faceUp = head.pitch() - y * VIEW_HALF_H * .6f;
    }
    mood.steer(faceRight, faceUp, t);
  } else if (s < stayUntil) {
    mood.steer(p.yaw, p.pitch, t);
  }
}

bool headOnItsWay() {
  std::lock_guard<std::mutex> hold(lock);
  return on;
}
// Asked to look somewhere the plain way, or home: a path under way is over.
void endPath() {
  std::lock_guard<std::mutex> hold(lock);
  on = false;
  faceUntil = 0;
}
}  // namespace Behaviors

extern "C" {

int bot_head_felt(float* right, float* up) {
  return inside([&] {
    int y = -1, p = -1;
    onLoop([&] {
      Head& head = Robot::head();
      y = head.position(SERVO_YAW), p = head.position(SERVO_PITCH);
      if (y >= 0 && right) *right = head.yawOf(y);
      if (p >= 0 && up) *up = head.pitchOf(p);
    });
    return int(y >= 0 && p >= 0);
  });
}

int bot_look_in(float right, float up, float seconds, bot_ease ease) {
  bot_place_to_look one = {right, up, fmaxf(0, seconds), ease};
  return inside([&] { return path(&one, 1, 1); });
}
int bot_look_by(float right, float up, float seconds, bot_ease ease) {
  float r = 0, u = 0;
  bot_head_at(&r, &u);
  return bot_look_in(r + right, u + up, seconds, ease);
}
int bot_look_along(const bot_place_to_look* to, int n, int round) {
  if (!to) return 0;
  return inside([&] { return path(to, n, max(0, round)); });
}
int bot_head_wait(void) {
  bot_wait(0.05f);
  for (int i = 0; i < 1200 && inside([] { return headOnItsWay() || now().headMoving; }); i++) bot_wait(0.05f);
  return 1;
}
static int back_and_forth(int n, float right, float up, float each) {
  bot_place_to_look to[MOST];
  float r = 0, u = 0;
  bot_head_at(&r, &u);
  n = constrain(n, 1, MOST / 2 - 1);
  int k = 0;
  for (int i = 0; i < n; i++) {
    to[k++] = {r + right, u + up, each / 2, BOT_SMOOTH};
    to[k++] = {r - right, u - up, each / 2, BOT_SMOOTH};
  }
  to[k++] = {r, u, each / 4, BOT_SMOOTH};
  return inside([&] { return path(to, k, 1); });
}
int bot_nod(int n, float degrees, float each) { return back_and_forth(n, 0, degrees / 2, each); }
int bot_shake_head(int n, float degrees, float each) { return back_and_forth(n, degrees / 2, 0, each); }
int bot_look_at_face(float seconds) {
  return inside([&] {
    if (held()) return 0;
    Senses s = now();
    std::lock_guard<std::mutex> hold(lock);
    on = false;
    faceRight = s.headRight, faceUp = s.headUp;
    faceUntil = secondsNow() + seconds;
    owner = mine();
    return 1;
  });
}
int bot_head_stay(float seconds) {
  return inside([&] {
    std::lock_guard<std::mutex> hold(lock);
    stayUntil = secondsNow() + seconds;
    owner = mine();
    return 1;
  });
}
int bot_head_free(float seconds) {
  return inside([&] {
    std::lock_guard<std::mutex> hold(lock);
    on = false;
    freeUntil = secondsNow() + seconds;
    owner = mine();
    return 1;
  });
}
int bot_head_speed(float how) {
  return inside([&] {
    onLoop([&] { Robot::head().speed(how); });
    std::lock_guard<std::mutex> hold(lock);
    owner = mine();
    return 1;
  });
}
int bot_head_limits(float left, float right, float down, float up) {
  return inside([&] {
    onLoop([&] { Robot::head().within(left, right, down, up); });
    std::lock_guard<std::mutex> hold(lock);
    owner = mine();
    return 1;
  });
}
}
