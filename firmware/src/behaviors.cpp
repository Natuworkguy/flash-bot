#include "behaviors.h"

#include <Preferences.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <setjmp.h>
#include <stdarg.h>

#include <deque>
#include <mutex>
#include <vector>

#include "behavior/core.h"

namespace Behaviors {
constexpr int LINES = 4, LINE = 96;

struct News {
  enum What { Touch, Zone, Finger, Side, Moved, Near, Battery, Minute, State, Person, Heard, Said, Face, Song, Card, Tag,
              Remote, Shown, Message, Run, Option, Bluetooth, BluetoothWords } what;
  int n = 0, m = 0;
  float x = 0, y = 0;
  String a, b, c;
};

struct Alarm {
  int number = 0;             // 0: free
  void (*fn)(void) = nullptr;
  uint32_t due = 0, every = 0;
  int at = -1;                // minutes into the day, for bot_daily
};

struct One {
  const bot_behavior* its = nullptr;
  bool off = false;        // switched off on the page
  bool paused = false;     // by another behavior, until the robot restarts
  bool stopped = false;    // turned off by itself: it crashed, or never waited
  bool ready = false;      // its globals are made
  bool asks = false;       // waits for its owner's OK
  char why[96] = "";
  char log[LINES][LINE] = {};
  int logged = 0;
  TaskHandle_t task = nullptr;
  volatile bool leave = false;   // asked to stop: it does at its next bot_ function
  volatile bool ending = false;  // in its on_stop, which it may finish
  volatile bool enough = false;  // ... no longer
  volatile bool gone = false;    // its task is about to end by itself
  volatile int inside = 0;       // in a bot_ function now: never cut off there
  volatile uint32_t waited = 0;  // when it last waited, or was called (millis)
  volatile uint32_t leftAt = 0;
  volatile bool calling = false;
  uint32_t tickMs = 50;
  int bright = 100;
  jmp_buf out;
  std::deque<News> news;
  Alarm alarms[16];
  int alarmNumber = 0;
};
}  // namespace Behaviors

using namespace Behaviors;

namespace {
constexpr int MOST = 8;                    // running at once: each has a stack in the chip's own memory
constexpr uint32_t STACK = 6144;
constexpr size_t LEAVE_FREE = 40 * 1024;   // of that memory for the rest of the robot, always
constexpr uint32_t NEVER_WAITS_MS = 5000;  // a function this long without bot_wait() is stopped
constexpr uint32_t STOP_MS = 1500;         // for on_stop
constexpr uint32_t ASK_EVERY_MS = 10000;   // between questions to Flash, each a real turn
constexpr uint32_t JOBS_MS = 8;            // of the main loop's time each pass
constexpr size_t MOST_NEWS = 16, MOST_ASKS = 24;

std::mutex lock;  // over everything below; held for moments, never while a behavior's own code runs
One* all = nullptr;
int total = 0;
Senses sensed;
std::deque<Ask> asks;
String offList, allowList;
bool changedNow = true, offKnown = false;
volatile uint32_t askedAt = 0;
TaskHandle_t loopTask = nullptr;

struct Job {
  void (*f)(void*);
  void* with;
  volatile bool done;
};
std::deque<Job*> jobs;

// Whose code runs on the main loop now, kept over a restart: one that crashes or hangs there is known as it starts.
constexpr uint32_t THEIRS_MARK = 0x54484549;
RTC_NOINIT_ATTR uint32_t theirsMark, theirsCode;
volatile uint32_t theirsSince = 0;
const char* loopBroke = "";

std::vector<void (*)(int)>& goners() {
  static std::vector<void (*)(int)> list;
  return list;
}
std::vector<void (*)(int, const bot_behavior*)>& turners() {
  static std::vector<void (*)(int, const bot_behavior*)> list;
  return list;
}

One* one_() {
  TaskHandle_t me = xTaskGetCurrentTaskHandle();
  for (int i = 0; i < total; i++)
    if (all[i].task == me) return &all[i];
  return nullptr;
}

bool named(const char* who, const char* name) {
  // WHO is "Nathan, Sam": the whole name, not a part of one.
  size_t n = name ? strlen(name) : 0;
  if (!n) return false;
  for (const char* at = who; *at;) {
    const char* end = strstr(at, ", ");
    size_t len = end ? size_t(end - at) : strlen(at);
    if (len == n && !strncasecmp(at, name, n)) return true;
    if (!end) break;
    at = end + 2;
  }
  return false;
}

bool takeNews(One* one, News& out) {
  std::lock_guard<std::mutex> hold(lock);
  if (one->news.empty()) return false;
  out = std::move(one->news.front());
  one->news.pop_front();
  return true;
}

void deliver(const bot_behavior* its, const News& n) {
  const char *a = n.a.c_str(), *b = n.b.c_str(), *c = n.c.c_str();
  switch (n.what) {
    case News::Touch: its->touch((bot_touch)n.n); break;
    case News::Zone: its->zone((bot_zone)n.n, n.m); break;
    case News::Finger: its->finger((bot_finger)n.n, int(n.x), int(n.y)); break;
    case News::Side: its->side((bot_side)n.n, (bot_side)n.m); break;
    case News::Moved: its->moved(n.x, n.y); break;
    case News::Near: its->near(n.n); break;
    case News::Battery: its->battery(n.n, n.m); break;
    case News::Minute: its->minute(n.n, n.m); break;
    case News::State: its->state((bot_state)n.n, (bot_state)n.m); break;
    case News::Person: its->person(a, n.n); break;
    case News::Heard: its->heard(a); break;
    case News::Said: its->said(a); break;
    case News::Face: its->face(a); break;
    case News::Song: its->song(a); break;
    case News::Card: its->card(a); break;
    case News::Tag: its->tag(a, b, c); break;
    case News::Remote: its->remote(a, b); break;
    case News::Shown: its->news(a, b); break;
    case News::Message: its->message(a, b); break;
    case News::Run: its->run(a); break;
    case News::Option: its->option(a); break;
    case News::Bluetooth: its->bluetooth(a, b, n.n); break;
    case News::BluetoothWords: its->bluetooth_words(a); break;
  }
}

bool wants(const bot_behavior* its, News::What what) {
  switch (what) {
    case News::Touch: return its->touch;
    case News::Zone: return its->zone;
    case News::Finger: return its->finger;
    case News::Side: return its->side;
    case News::Moved: return its->moved;
    case News::Near: return its->near;
    case News::Battery: return its->battery;
    case News::Minute: return its->minute;
    case News::State: return its->state;
    case News::Person: return its->person;
    case News::Heard: return its->heard;
    case News::Said: return its->said;
    case News::Face: return its->face;
    case News::Song: return its->song;
    case News::Card: return its->card;
    case News::Tag: return its->tag;
    case News::Remote: return its->remote;
    case News::Shown: return its->news;
    case News::Message: return its->message;
    case News::Run: return its->run;
    case News::Option: return its->option;
    case News::Bluetooth: return its->bluetooth;
    case News::BluetoothWords: return its->bluetooth_words;
  }
  return false;
}

// One of its alarms that is due, or nullptr: moved on to its next time, or let go.
void (*dueAlarm(One* one))(void) {
  uint32_t t = millis();
  int day = -1;
  for (Alarm& a : one->alarms) {
    if (!a.number) continue;
    if (a.at >= 0) {
      if (day < 0) {
        std::lock_guard<std::mutex> hold(lock);
        day = sensed.hour < 0 ? -2 : sensed.hour * 60 + sensed.minute;
      }
      // EVERY holds the minute it last rang in, so it rings once in it.
      if (day != a.at) a.every = 0;
      else if (!a.every) return a.every = 1, a.fn;
      continue;
    }
    if (int32_t(t - a.due) < 0) continue;
    void (*fn)(void) = a.fn;
    if (a.every) {
      a.due += a.every;
      if (int32_t(t - a.due) >= 0) a.due = t + a.every;  // it was busy a while: not all the missed ones at once
    } else {
      a.number = 0;
    }
    return fn;
  }
  return nullptr;
}

int addAlarm(void (*fn)(void), uint32_t in, uint32_t every, int at) {
  return inside([&] {
    One* one = one_();
    if (!one || !fn) return 0;
    for (Alarm& a : one->alarms) {
      if (a.number) continue;
      a.fn = fn;
      a.due = millis() + in;
      a.every = every;
      a.at = at;
      return a.number = ++one->alarmNumber;
    }
    return 0;
  });
}

void behaviorTask(void* arg) {
  One* one = (One*)arg;
  const bot_behavior* its = one->its;
  // What it was told last, kept past a longjmp (which would skip a local one's ending).
  News* told = new News;
  if (!setjmp(one->out)) {
    if (its->ready && !one->ready) one->ready = true, call([&] { its->ready(); });
    if (its->start && !one->leave) call([&] { its->start(); });
    uint32_t ticked = millis();
    while (!one->leave) {
      if (takeNews(one, *told)) {
        call([&] { deliver(its, *told); });
        continue;
      }
      if (void (*alarm)(void) = dueAlarm(one)) {
        call(alarm);
        continue;
      }
      uint32_t at = millis();
      if (its->tick && at - ticked >= one->tickMs) {
        float seconds = (at - ticked) / 1000.0f;
        ticked = at;
        call([&] { its->tick(seconds); });
      }
      for (auto& turn : turners()) turn(int(one - all), its);
      vTaskDelay(pdMS_TO_TICKS(5));
    }
  }
  one->calling = false;
  if (its->stop && !one->stopped) {
    one->ending = true;
    if (!setjmp(one->out)) its->stop();
  }
  delete told;
  one->gone = true;
  vTaskDelete(nullptr);
}

// Runs in the main loop. Its own memory (malloc in a behavior) isn't given back when it is cut off here.
void startOne(One& one) {
  uint32_t stack = one.its->stack ? constrain(*one.its->stack, 2048, 32768) : STACK;
  size_t room = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  size_t piece = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  one.leave = one.gone = one.calling = one.ending = one.enough = false;
  one.inside = 0;
  one.tickMs = 50;
  one.bright = 100;
  for (Alarm& a : one.alarms) a = Alarm();
  one.waited = millis();
  char name[16];
  snprintf(name, sizeof name, "b:%s", one.its->id);  // the crash record names it, cut to what fits
  if (room < LEAVE_FREE + stack || piece < stack + 1024 ||
      xTaskCreatePinnedToCore(behaviorTask, name, stack, &one, 1, &one.task, 1) != pdPASS) {
    one.task = nullptr;
    one.stopped = true;
    strlcpy(one.why, "There isn't enough memory for another one: turn one off.", sizeof one.why);
  }
  changedNow = true;
}

bool offNow(const char* id) { return (String(",") + offList + ",").indexOf(String(",") + id + ",") >= 0; }

const struct { uint32_t bit; const char* name; } USES[] = {
    {BOT_USES_CAMERA, "camera"}, {BOT_USES_MICROPHONE, "microphone"}, {BOT_USES_NETWORK, "network"}};

// What this one uses and its owner hasn't let it yet. "pong:camera+network,wave:network" is what they let.
uint32_t notAllowed(const bot_behavior* its) {
  uint32_t missing = its->uses & BOT_USES_ASKED;
  if (!missing) return 0;
  String list = String(",") + allowList + ",";
  int at = list.indexOf(String(",") + its->id + ":");
  if (at < 0) return missing;
  const char* from = list.c_str() + at + 1 + strlen(its->id);
  const char* end = strchr(from, ',');
  for (auto& u : USES) {
    const char* found = strstr(from, u.name);
    if (found && found < end) missing &= ~u.bit;
  }
  return missing;
}

void tellOne(One& one, const News& news) {
  if (!one.task || one.leave || !wants(one.its, news.what)) return;
  // A finger moving: only where it is now matters.
  if (news.what == News::Finger && news.n == BOT_FINGER_MOVE && !one.news.empty() && one.news.back().what == News::Finger &&
      one.news.back().n == BOT_FINGER_MOVE)
    one.news.pop_back();
  if (one.news.size() >= MOST_NEWS) one.news.pop_front();  // busy a long while: the oldest goes
  one.news.push_back(news);
}

void tellAll(News::What what, const String& a, const String& b, int n, int m, float x = 0, float y = 0, const String& c = "") {
  std::lock_guard<std::mutex> hold(lock);
  News news;
  news.what = what;
  news.a = a;
  news.b = b;
  news.c = c;
  news.n = n;
  news.m = m;
  news.x = x;
  news.y = y;
  for (int i = 0; i < total; i++) tellOne(all[i], news);
}

void ended(int which) {
  {
    std::lock_guard<std::mutex> hold(lock);
    all[which].task = nullptr;
    all[which].news.clear();
    changedNow = true;
  }
  for (auto& f : goners()) f(which);
}
}  // namespace

namespace Behaviors {

// --- core.h -------------------------------------------------------------------------------------------

One* stepIn() {
  One* one = one_();
  if (one) one->inside = one->inside + 1;
  return one;
}

void stepOut(One* one) {
  if (!one) return;
  one->inside = one->inside - 1;
  if (one->leave && !one->inside && (!one->ending || one->enough)) longjmp(one->out, 1);
}

int mine() {
  One* one = one_();
  return one ? int(one - all) : -1;
}
const bot_behavior* behaviorAt(int which) { return which >= 0 && which < total ? all[which].its : nullptr; }
bool leaving() {
  One* one = one_();
  return one && one->leave && (!one->ending || one->enough);
}
void waiting() {
  One* one = one_();
  if (one && !one->leave) one->waited = millis();
}

void callBegins() {
  One* one = one_();
  if (!one) return;
  one->waited = millis();
  one->calling = true;
}
void callEnds() {
  One* one = one_();
  if (one) one->calling = false;
}

void onLoop(void (*f)(void*), void* with) {
  if (xTaskGetCurrentTaskHandle() == loopTask) {
    f(with);
    return;
  }
  if (!loopTask) return;  // before the robot has started: nothing to do it on yet
  Job job{f, with, false};
  {
    std::lock_guard<std::mutex> hold(lock);
    jobs.push_back(&job);
  }
  while (!job.done) {
    waiting();
    vTaskDelay(1);
  }
}

void theirsOnLoop(int which, void (*f)(void*), void* with) {
  const bot_behavior* its = behaviorAt(which);
  theirsCode = its ? its->code : 0;
  theirsMark = THEIRS_MARK;
  theirsSince = millis() | 1;
  f(with);
  theirsSince = 0;
  theirsMark = 0;
}

int asking(Ask::What what, const char* a, const char* b, float x, float y, uint32_t n) {
  Ask ask;
  ask.what = what;
  ask.a = a ? a : "";
  ask.b = b ? b : "";
  ask.x = x;
  ask.y = y;
  ask.n = n;
  ask.who = mine();
  std::lock_guard<std::mutex> hold(lock);
  if (sensed.held || asks.size() >= MOST_ASKS) return 0;
  asks.push_back(std::move(ask));
  return 1;
}

Senses now() {
  std::lock_guard<std::mutex> hold(lock);
  return sensed;
}
int lightsBrightness() {
  One* one = one_();
  return one ? one->bright : 100;
}
bool held() {
  std::lock_guard<std::mutex> hold(lock);
  return sensed.held;
}

int indexOf(const char* id) {
  for (int i = 0; id && i < total; i++)
    if (!strcmp(all[i].its->id, id)) return i;
  return -1;
}
bool running(int which) { return which >= 0 && which < total && all[which].task && !all[which].leave; }
void pauseOne(int which, bool on) {
  if (which < 0 || which >= total) return;
  std::lock_guard<std::mutex> hold(lock);
  all[which].paused = on;
  changedNow = true;
}

void tellMessage(int to, int except, const char* from, const String& text) {
  std::lock_guard<std::mutex> hold(lock);
  News news;
  news.what = News::Message;
  news.a = from;
  news.b = text;
  for (int i = 0; i < total; i++)
    if ((to < 0 || i == to) && i != except) tellOne(all[i], news);
}

void optionChanged(int which, const String& name) {
  std::lock_guard<std::mutex> hold(lock);
  News news;
  news.what = News::Option;
  news.a = name;
  if (which >= 0 && which < total) tellOne(all[which], news);
}
void bluetoothSeen(const char* name, const char* address, int strength) {
  tellAll(News::Bluetooth, name, address, strength, 0);
}
void bluetoothWords(const char* words) { tellAll(News::BluetoothWords, words, "", 0, 0); }

void onGone(void (*f)(int)) { goners().push_back(f); }
void eachTurn(void (*f)(int, const bot_behavior*)) { turners().push_back(f); }

// --- behaviors.h: the main loop's side ------------------------------------------------------------------

const char* brokeLoop() { return loopBroke; }

void begin(const char* crashed, int crashes) {
  loopTask = xTaskGetCurrentTaskHandle();
  uint32_t loopCrash = theirsMark == THEIRS_MARK ? theirsCode : 0;
  theirsMark = 0;
  total = bot_behavior_count;
  if (!total) return;
  all = new One[total];
  Preferences kept;
  bool store = kept.begin("behaviors", false);
  int which = -1, alike = 0;
  if (crashed && !strncmp(crashed, "b:", 2)) {
    for (int i = 0; i < total; i++)
      if (!strncmp(bot_behaviors[i].id, crashed + 2, 13)) which = i, alike++;
  }
  for (int i = 0; i < total; i++) {
    One& one = all[i];
    one.its = &bot_behaviors[i];
    char key[16];
    snprintf(key, sizeof key, "%08lx", (unsigned long)one.its->code);
    // The task's name holds 13 characters of its id: two alike that far are both off, to be sure.
    bool its = (alike && !strncmp(one.its->id, bot_behaviors[which].id, 13)) || (loopCrash && loopCrash == one.its->code);
    if (loopCrash && loopCrash == one.its->code) loopBroke = one.its->id;
    if (its && store) kept.putBool(key, true);
    if (store && kept.isKey(key)) {
      one.stopped = true;
      strlcpy(one.why, "It crashed the robot. Change its code, or turn it on again to retry.", sizeof one.why);
    } else if (crashes >= 3) {
      one.stopped = true;
      strlcpy(one.why, "The robot kept crashing as it started, so none run until it restarts.", sizeof one.why);
    } else if (crashes == 2 && (one.its->uses & BOT_USES_DIRECT)) {
      one.stopped = true;
      strlcpy(one.why, "The robot crashed twice, so those with direct access are off until it restarts.", sizeof one.why);
    }
  }
  if (store) kept.end();
  // One of theirs on the main loop that hangs there takes the whole robot with it: after 5 seconds it restarts, and
  // that one is off.
  bool direct = false;
  for (int i = 0; i < total; i++) direct |= (all[i].its->uses & BOT_USES_DIRECT) != 0;
  if (direct) {
    xTaskCreatePinnedToCore([](void*) {
      for (;;) {
        vTaskDelay(pdMS_TO_TICKS(500));
        uint32_t since = theirsSince;
        if (since && millis() - since > NEVER_WAITS_MS) esp_restart();
      }
    }, "b-guard", 2048, nullptr, 3, nullptr, 0);
  }
}

void switchedOff(const String& list) {
  std::lock_guard<std::mutex> hold(lock);
  offKnown = true;
  if (list == offList) return;
  offList = list;
  changedNow = true;
}

void allowed(const String& list) {
  std::lock_guard<std::mutex> hold(lock);
  if (list == allowList) return;
  allowList = list;
  changedNow = true;
}

void forgive(const char* id) {
  for (int i = 0; i < total; i++) {
    One& one = all[i];
    if (strcmp(one.its->id, id) || !one.stopped) continue;
    Preferences kept;
    if (kept.begin("behaviors", false)) {
      char key[16];
      snprintf(key, sizeof key, "%08lx", (unsigned long)one.its->code);
      if (kept.isKey(key)) kept.remove(key);
      kept.end();
    }
    std::lock_guard<std::mutex> hold(lock);
    one.stopped = false;
    one.why[0] = 0;
    changedNow = true;
  }
}

void senses(const Senses& s) {
  std::lock_guard<std::mutex> hold(lock);
  sensed = s;
}

bool next(Ask& out) {
  std::lock_guard<std::mutex> hold(lock);
  if (asks.empty()) return false;
  out = std::move(asks.front());
  asks.pop_front();
  return true;
}

void doJobs() {
  uint32_t from = millis();
  do {
    Job* job = nullptr;
    {
      std::lock_guard<std::mutex> hold(lock);
      if (jobs.empty()) return;
      job = jobs.front();
      jobs.pop_front();
    }
    job->f(job->with);
    job->done = true;  // from here on it isn't ours: it lives in what waits for it
  } while (millis() - from < JOBS_MS);
}

void tick() {
  static uint32_t lookedAt = 0;
  uint32_t t = millis();
  // Which are off comes from Flash: waited for a little, so one switched off doesn't run as it starts.
  if (!total || t - lookedAt < 100 || (!offKnown && t < 20000)) return;
  lookedAt = t;
  int running = 0;
  for (int i = 0; i < total; i++) {
    One& one = all[i];
    bool off, asksNow;
    {
      std::lock_guard<std::mutex> hold(lock);
      off = offNow(one.its->id) || one.paused;
      asksNow = notAllowed(one.its) != 0;
    }
    if (off != one.off) one.off = off, changedNow = true;
    if (asksNow != one.asks) one.asks = asksNow, changedNow = true;
    if (one.task && one.gone) ended(i);
    if (one.task && one.calling && !one.inside && int32_t(t - one.waited) > int32_t(NEVER_WAITS_MS) && !one.stopped && !one.leave) {
      one.stopped = true;
      strlcpy(one.why, "It ran 5 seconds without bot_wait(). Add one, or turn it on again to retry.", sizeof one.why);
      changedNow = true;
    }
    if (one.task && (one.off || one.stopped || one.asks)) {
      if (!one.leave) {
        one.leave = true;
        one.leftAt = t;
      } else if (t - one.leftAt > STOP_MS) {
        one.enough = true;
        if (t - one.leftAt > STOP_MS + 1000) {
          // It never came to a bot_ function to stop at: cut off, but never inside one (it could hold a lock).
          vTaskSuspend(one.task);
          if (one.inside || one.gone) {
            vTaskResume(one.task);
          } else {
            vTaskDelete(one.task);
            ended(i);
          }
        }
      }
    }
    if (one.task) running++;
  }
  for (int i = 0; i < total && running < MOST; i++) {
    One& one = all[i];
    if (one.task || one.off || one.stopped || one.asks) continue;
    startOne(one);
    running++;
  }
}

void touched(bot_touch how) { tellAll(News::Touch, "", "", how, 0); }
void zone(bot_zone where, int firmly) { tellAll(News::Zone, "", "", where, firmly); }
void finger(bot_finger what, int x, int y) { tellAll(News::Finger, "", "", what, 0, x, y); }
void side(bot_side now, bot_side before) { tellAll(News::Side, "", "", now, before); }
void moved(float right, float up) { tellAll(News::Moved, "", "", 0, 0, right, up); }
void near(int how) { tellAll(News::Near, "", "", how, 0); }
void battery(int percent, bool charging) { tellAll(News::Battery, "", "", percent, charging); }
void minute(int hour, int minute) { tellAll(News::Minute, "", "", hour, minute); }
void state(bot_state to, bot_state from) { tellAll(News::State, "", "", to, from); }
void person(const char* name, bool here) { tellAll(News::Person, name, "", here, 0); }
void heard(const String& words) { tellAll(News::Heard, words, "", 0, 0); }
void said(const String& words) { tellAll(News::Said, words, "", 0, 0); }
void faced(const String& name) { tellAll(News::Face, name, "", 0, 0); }
void song(const String& title) { tellAll(News::Song, title, "", 0, 0); }
void card(const String& name) { tellAll(News::Card, name, "", 0, 0); }
void tag(const String& number, const String& kind, const String& words) { tellAll(News::Tag, number, kind, 0, 0, 0, 0, words); }
void remote(const String& name, const String& code) { tellAll(News::Remote, name, code, 0, 0); }
void news(const String& title, const String& text) { tellAll(News::Shown, title, text, 0, 0); }
void message(const char* from, const String& text) { tellMessage(-1, -1, from, text); }

bool run(const char* id, const String& words) {
  std::lock_guard<std::mutex> hold(lock);
  int which = indexOf(id);
  if (which < 0 || !all[which].task || !all[which].its->run) return false;
  News news;
  news.what = News::Run;
  news.a = words;
  tellOne(all[which], news);
  return true;
}

int count() { return total; }

bool any(size_t hook) {
  for (int i = 0; i < total; i++)
    if (all[i].task && *(void* const*)((const char*)all[i].its + hook)) return true;
  return false;
}

bool changed() {
  std::lock_guard<std::mutex> hold(lock);
  bool was = changedNow;
  changedNow = false;
  return was;
}

void describe(JsonArray list) {
  std::lock_guard<std::mutex> hold(lock);
  for (int i = 0; i < total; i++) {
    One& one = all[i];
    JsonObject o = list.add<JsonObject>();
    o["id"] = one.its->id;
    o["code"] = one.its->code;
    o["state"] = one.off ? "off" : one.stopped ? "stopped" : one.asks ? "asks" : one.task ? "on" : "waiting";
    if (one.stopped && one.why[0]) o["why"] = String(one.why);
    if (one.its->run) o["run"] = true;
    if (one.its->uses & BOT_USES_DIRECT) o["direct"] = true;
    if (one.its->uses & BOT_USES_ASKED) {
      String wants;
      for (auto& u : USES)
        if (one.its->uses & u.bit) wants = wants + (wants.length() ? "+" : "") + u.name;
      o["wants"] = wants;
    }
    // Its last lines, as many as fit: a signal holds 4,000 characters.
    String lines;
    int left = 3300 - int(measureJson(list));
    for (int k = 0; k < LINES && k < one.logged; k++) {
      const char* line = one.log[(one.logged - 1 - k) % LINES];
      if (int(lines.length() + strlen(line)) + 40 > left) break;
      lines = k ? String(line) + "\n" + lines : String(line);
    }
    if (lines.length()) o["log"] = lines;
  }
}
}  // namespace Behaviors

// --- flashbot/robot.h, and what flashbot.h began with ------------------------------------------------------

extern "C" {

int bot_face(const char* name, float seconds) { return inside([&] { return asking(Ask::Face, name, "", seconds); }); }
int bot_look(float right, float up) { return inside([&] { return asking(Ask::Look, "", "", right, up); }); }
int bot_home(void) { return inside([&] { return asking(Ask::Home); }); }
int bot_lights(bot_glow how, uint32_t colour, float seconds) { return bot_lights_at(how, colour, seconds, 1); }
int bot_lights_at(bot_glow how, uint32_t colour, float seconds, float speed) {
  // The speed goes in with how, in hundredths over it.
  return inside([&] { return asking(Ask::Lights, "", "", seconds, how + 10 * int(constrain(speed, 0.1f, 4.0f) * 100),
                                   lightsBrightness() < 100 ? bot_dim(colour, lightsBrightness() / 100.0f) : colour); });
}
int bot_lights_brightness(int percent) {
  return inside([&] {
    One* one = one_();
    if (one) one->bright = constrain(percent, 0, 100);
    return int(one != nullptr);
  });
}
int bot_beep(void) { return inside([&] { return asking(Ask::Beep); }); }
int bot_tune(int which) { return inside([&] { return asking(Ask::Tune, "", "", which); }); }
int bot_show(const char* title, const char* text) { return bot_card("notify", title, text); }
int bot_card(const char* kind, const char* title, const char* text) {
  static const char* const kinds[] = {"notify", "done", "warn", "ping", "hello", "alarm"};
  int which = 0;
  for (int i = 0; i < 6; i++)
    if (kind && !strcmp(kind, kinds[i])) which = i;
  return inside([&] { return asking(Ask::Show, title, text, which); });
}
int bot_picture(const char* art, const char* colours, float seconds) {
  return inside([&] { return asking(Ask::Picture, art, colours, seconds); });
}
int bot_press(const char* button) { return inside([&] { return asking(Ask::Press, button); }); }
int bot_wake(void) { return inside([&] { return asking(Ask::Wake); }); }
int bot_sleep(void) { return inside([&] { return asking(Ask::Sleep); }); }

int bot_say(const char* words) {
  return inside([&] {
    std::lock_guard<std::mutex> hold(lock);
    // One line at a time: said now, it counts as talking until the robot says otherwise.
    if (!words || !*words || sensed.talking || sensed.held || asks.size() >= MOST_ASKS) return 0;
    Ask ask;
    ask.what = Ask::Say;
    ask.a = words;
    asks.push_back(std::move(ask));
    sensed.talking = true;
    return 1;
  });
}

int bot_ask(const char* question) {
  return inside([&] {
    if (!question || !*question || (askedAt && millis() - askedAt <= ASK_EVERY_MS)) return 0;
    int did = asking(Ask::Flash, question);
    if (did) askedAt = millis() | 1;
    return did;
  });
}

bot_state bot_doing(void) { return inside([] { return now().state; }); }
float bot_doing_for(void) { return inside([] { return now().stateFor; }); }
int bot_talking(void) { return inside([] { return int(now().talking); }); }
int bot_working(void) { return inside([] { return now().busy; }); }
int bot_online(void) { return inside([] { return int(now().online); }); }
int bot_touched(void) { return inside([] { return int(now().touched); }); }
int bot_zone_now(bot_zone where) { return inside([&] { return now().zones[constrain((int)where, 0, 2)]; }); }
int bot_sees(float* right, float* up) {
  return inside([&] {
    Senses s = now();
    if (right) *right = s.right;
    if (up) *up = s.up;
    return int(s.sees);
  });
}
int bot_sees_person(const char* name) { return inside([&] { return int(named(now().who, name)); }); }
void bot_tilt(float* x, float* y, float* z) {
  inside([&] {
    Senses s = now();
    if (x) *x = s.x;
    if (y) *y = s.y;
    if (z) *z = s.z;
  });
}
void bot_turning(float* x, float* y, float* z) {
  inside([&] {
    Senses s = now();
    if (x) *x = s.turnX;
    if (y) *y = s.turnY;
    if (z) *z = s.turnZ;
  });
}
int bot_compass(float* x, float* y, float* z) {
  return inside([&] {
    Senses s = now();
    if (x) *x = s.magX;
    if (y) *y = s.magY;
    if (z) *z = s.magZ;
    return int(s.hasMag);
  });
}
int bot_heading(float* degrees) {
  return inside([&] {
    // The field laid flat is north; the way it faces laid flat (its screen's, or lying down, its top's): the angle between.
    Senses s = now();
    if (!s.hasMag) return 0;
    float g = sqrtf(s.x * s.x + s.y * s.y + s.z * s.z);
    if (g < 0.3f) return 0;
    const float u[3] = {s.x / g, s.y / g, s.z / g};
    const bool flat = fabsf(u[2]) > .8f;
    float n[3] = {s.magX, s.magY, s.magZ}, f[3] = {0, flat ? 1.0f : 0, flat ? 0 : 1.0f};
    float un = n[0] * u[0] + n[1] * u[1] + n[2] * u[2], uf = f[1] * u[1] + f[2] * u[2];
    for (int i = 0; i < 3; i++) n[i] -= un * u[i], f[i] -= uf * u[i];
    float across = (n[1] * f[2] - n[2] * f[1]) * u[0] + (n[2] * f[0] - n[0] * f[2]) * u[1] + (n[0] * f[1] - n[1] * f[0]) * u[2];
    float d = atan2f(-across, n[0] * f[0] + n[1] * f[1] + n[2] * f[2]) * 57.29578f;
    if (degrees) *degrees = d < 0 ? d + 360 : d;
    return 1;
  });
}
bot_side bot_side_now(void) { return inside([] { return now().side; }); }
float bot_shaking(void) { return inside([] { return now().shaking; }); }
int bot_light(void) { return inside([] { return now().light; }); }
int bot_battery(void) { return inside([] { return now().battery; }); }
int bot_charging(void) { return inside([] { return int(now().charging); }); }
int bot_power(float* volts, float* amps) {
  return inside([&] {
    Senses s = now();
    if (volts) *volts = s.volts;
    if (amps) *amps = s.amps;
    return int(s.volts > 0);
  });
}
int bot_head_at(float* right, float* up) {
  return inside([&] {
    Senses s = now();
    if (right) *right = s.headRight;
    if (up) *up = s.headUp;
    return 1;
  });
}
int bot_head_moving(void) { return inside([] { return int(now().headMoving); }); }
int bot_neck(int* celsius, int* strain) {
  return inside([&] {
    Senses s = now();
    if (celsius) *celsius = s.neckC;
    if (strain) *strain = s.neckLoad / 10;
    return int(s.neckC >= 0);
  });
}
int bot_finger_at(int* x, int* y) {
  return inside([&] {
    Senses s = now();
    if (x) *x = s.fingerX;
    if (y) *y = s.fingerY;
    return int(s.fingerX >= 0);
  });
}
uint32_t bot_eye_colour(void) { return inside([] { return now().eyes; }); }
int bot_clock(int* hour, int* minute) {
  return inside([&] {
    Senses s = now();
    if (hour) *hour = s.hour < 0 ? 0 : s.hour;
    if (minute) *minute = s.minute;
    return int(s.hour >= 0);
  });
}
float bot_seconds(void) { return millis() / 1000.0f; }
uint32_t bot_millis(void) { return millis(); }
uint32_t bot_micros(void) { return micros(); }
int bot_random(int low, int high) {
  if (high <= low) return low;
  return low + int(esp_random() % (uint32_t(high) - uint32_t(low) + 1));
}
float bot_chance(void) { return (esp_random() >> 8) / 16777216.0f; }

int bot_ticks(int a_second) {
  return inside([&] {
    One* one = one_();
    if (one) one->tickMs = 1000 / constrain(a_second, 1, 100);
    return int(one != nullptr);
  });
}
int bot_every(float seconds, void (*do_it)(void)) {
  uint32_t ms = constrain(seconds, 0.01f, 2000000.0f) * 1000;
  return addAlarm(do_it, ms, ms, -1);
}
int bot_after(float seconds, void (*do_it)(void)) {
  return addAlarm(do_it, uint32_t(constrain(seconds, 0.0f, 2000000.0f) * 1000), 0, -1);
}
int bot_daily(int hour, int minute, void (*do_it)(void)) {
  if (hour < 0 || hour > 23 || minute < 0 || minute > 59) return 0;
  return addAlarm(do_it, 0, 0, hour * 60 + minute);
}
int bot_cancel(int number) {
  return inside([&] {
    One* one = one_();
    int did = 0;
    if (one && number)
      for (Alarm& a : one->alarms)
        if (a.number == number) a.number = 0, did = 1;
    return did;
  });
}

void bot_wait(float seconds) {
  inside([&] {
    uint32_t from = millis(), ms = seconds > 0 ? uint32_t(fminf(seconds, 86400) * 1000) : 0;
    // In short waits, so one asked to stop does so soon.
    do {
      vTaskDelay(pdMS_TO_TICKS(ms < 10 ? (ms ? ms : 1) : 10));
      waiting();
    } while (millis() - from < ms && !leaving());
  });
}

void bot_log(const char* format, ...) {
  One* one = stepIn();
  char line[LINE];
  va_list args;
  va_start(args, format);
  vsnprintf(line, sizeof line, format, args);
  va_end(args);
  Serial.printf("[%s] %s\n", one ? one->its->id : "?", line);
  if (one) {
    std::lock_guard<std::mutex> hold(lock);
    // The same again is said once.
    if (!one->logged || strcmp(one->log[(one->logged - 1) % LINES], line)) {
      strlcpy(one->log[one->logged++ % LINES], line, LINE);
      changedNow = true;
    }
  }
  stepOut(one);
}

void bot_stop(const char* why) {
  One* one = one_();
  if (one) {
    std::lock_guard<std::mutex> hold(lock);
    strlcpy(one->why, why && *why ? why : "It turned itself off.", sizeof one->why);
    one->stopped = true;
    changedNow = true;
  }
  while (one) {
    inside([&] { vTaskDelay(pdMS_TO_TICKS(10)); });  // it leaves here
  }
  for (;;) vTaskDelete(nullptr);
}

int bot_tell(const char* behavior, const char* text) {
  return inside([&] {
    int me = mine(), to = behavior ? indexOf(behavior) : -1;
    if (behavior && to < 0) return 0;
    const bot_behavior* its = behaviorAt(me);
    tellMessage(to, behavior ? -1 : me, its ? its->id : "", text ? text : "");
    return 1;
  });
}
int bot_run(const char* behavior, const char* words) {
  return inside([&] { return int(behavior && Behaviors::run(behavior, words ? words : "")); });
}
int bot_switch(const char* behavior, int on) {
  return inside([&] {
    int which = indexOf(behavior);
    pauseOne(which, !on);
    return int(which >= 0);
  });
}
int bot_behavior_on(const char* behavior) { return inside([&] { return int(running(indexOf(behavior))); }); }
}
