#include "behaviors.h"

#include <Preferences.h>
#include <esp_heap_caps.h>
#include <setjmp.h>
#include <stdarg.h>

#include <deque>
#include <mutex>

namespace {
constexpr int MOST = 8;                    // running at once: each has a stack in the chip's own memory
constexpr uint32_t STACK = 6144;
constexpr size_t LEAVE_FREE = 40 * 1024;   // of that memory for the rest of the robot, always
constexpr uint32_t TICK_MS = 50;
constexpr uint32_t NEVER_WAITS_MS = 5000;  // a function this long without bot_wait() is stopped
constexpr uint32_t ASK_EVERY_MS = 10000;   // between questions to Flash, each a real turn
constexpr size_t MOST_NEWS = 8, MOST_ASKS = 24;

struct News {
  enum What { Touch, State, Person, Heard, Card, Shown, Run } what;
  int n = 0, m = 0;
  String a, b;
};

struct One {
  const bot_behavior* its = nullptr;
  bool off = false;        // switched off on the page
  bool stopped = false;    // turned off by itself: it crashed, or never waited
  char why[80] = "";
  char log[80] = "";
  TaskHandle_t task = nullptr;
  volatile bool leave = false;   // asked to stop: it does at its next bot_ function
  volatile bool gone = false;    // its task is about to end by itself
  volatile int inside = 0;       // in a bot_ function now: never cut off there
  volatile uint32_t waited = 0;  // when it last waited, or was called (millis)
  volatile bool calling = false;
  jmp_buf out;
  std::deque<News> news;
};

std::mutex lock;  // over everything below; held for moments, never while a behavior's own code runs
One* all = nullptr;
int total = 0;
Behaviors::Senses sensed;
std::deque<Behaviors::Ask> asks;
String offList;
bool changedNow = true, offKnown = false;
volatile uint32_t askedAt = 0;

One* mine() {
  TaskHandle_t me = xTaskGetCurrentTaskHandle();
  for (int i = 0; i < total; i++)
    if (all[i].task == me) return &all[i];
  return nullptr;
}

// Around each bot_ function: inside it the behavior is never cut off, and leaving it, one asked to stop does.
// (No String or lock may be alive where it leaves: longjmp skips their endings.)
void stepOut(One* one) {
  if (!one) return;
  one->inside = one->inside - 1;
  if (one->leave && !one->inside) longjmp(one->out, 1);
}
One* stepIn() {
  One* one = mine();
  if (one) one->inside = one->inside + 1;
  return one;
}

int put(Behaviors::Ask&& ask) {
  std::lock_guard<std::mutex> hold(lock);
  if (sensed.held || asks.size() >= MOST_ASKS) return 0;
  asks.push_back(std::move(ask));
  return 1;
}

int asking(Behaviors::Ask::What what, const char* a = "", const char* b = "", float x = 0, float y = 0, uint32_t n = 0) {
  Behaviors::Ask ask;
  ask.what = what;
  ask.a = a ? a : "";
  ask.b = b ? b : "";
  ask.x = x;
  ask.y = y;
  ask.n = n;
  return put(std::move(ask));
}

Behaviors::Senses now() {
  One* one = stepIn();
  Behaviors::Senses s;
  {
    std::lock_guard<std::mutex> hold(lock);
    s = sensed;
  }
  stepOut(one);
  return s;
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
  switch (n.what) {
    case News::Touch: its->touch((bot_touch)n.n); break;
    case News::State: its->state((bot_state)n.n, (bot_state)n.m); break;
    case News::Person: its->person(n.a.c_str(), n.n); break;
    case News::Heard: its->heard(n.a.c_str()); break;
    case News::Card: its->card(n.a.c_str()); break;
    case News::Shown: its->news(n.a.c_str(), n.b.c_str()); break;
    case News::Run: its->run(n.a.c_str()); break;
  }
}

bool wants(const bot_behavior* its, News::What what) {
  switch (what) {
    case News::Touch: return its->touch;
    case News::State: return its->state;
    case News::Person: return its->person;
    case News::Heard: return its->heard;
    case News::Card: return its->card;
    case News::Shown: return its->news;
    case News::Run: return its->run;
  }
  return false;
}

void behaviorTask(void* arg) {
  One* one = (One*)arg;
  const bot_behavior* its = one->its;
  // What it was told last, kept past a longjmp (which would skip a local one's ending).
  News* told = new News;
  if (!setjmp(one->out)) {
    if (its->start && !one->leave) {
      one->waited = millis();
      one->calling = true;
      its->start();
      one->calling = false;
    }
    uint32_t ticked = millis();
    while (!one->leave) {
      if (takeNews(one, *told)) {
        one->waited = millis();
        one->calling = true;
        deliver(its, *told);
        one->calling = false;
        continue;
      }
      uint32_t at = millis();
      if (its->tick && at - ticked >= TICK_MS) {
        float seconds = (at - ticked) / 1000.0f;
        ticked = at;
        one->waited = at;
        one->calling = true;
        its->tick(seconds);
        one->calling = false;
      }
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
  one->calling = false;
  delete told;
  one->gone = true;
  vTaskDelete(nullptr);
}

// Runs in the main loop. Its own memory (malloc in a behavior) isn't given back when it is cut off here.
void startOne(One& one) {
  size_t room = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  size_t piece = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  one.leave = one.gone = one.calling = false;
  one.inside = 0;
  one.waited = millis();
  char name[16];
  snprintf(name, sizeof name, "b:%s", one.its->id);  // the crash record names it, cut to what fits
  if (room < LEAVE_FREE + STACK || piece < STACK + 1024 ||
      xTaskCreatePinnedToCore(behaviorTask, name, STACK, &one, 1, &one.task, 1) != pdPASS) {
    one.task = nullptr;
    one.stopped = true;
    strlcpy(one.why, "There isn't enough memory for another one: turn one off.", sizeof one.why);
  }
  changedNow = true;
}

bool offNow(const char* id) { return (String(",") + offList + ",").indexOf(String(",") + id + ",") >= 0; }

void tellAll(News::What what, const String& a, const String& b, int n, int m) {
  std::lock_guard<std::mutex> hold(lock);
  for (int i = 0; i < total; i++) {
    One& one = all[i];
    if (!one.task || !wants(one.its, what)) continue;
    if (one.news.size() >= MOST_NEWS) one.news.pop_front();  // busy a long while: the oldest goes
    News news;
    news.what = what;
    news.a = a;
    news.b = b;
    news.n = n;
    news.m = m;
    one.news.push_back(std::move(news));
  }
}
}  // namespace

namespace Behaviors {

void begin(const char* crashed, bool quick) {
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
    if (alike && !strncmp(one.its->id, bot_behaviors[which].id, 13) && store) kept.putBool(key, true);
    if (store && kept.isKey(key)) {
      one.stopped = true;
      strlcpy(one.why, "It crashed the robot. Change its code, or turn it on again to retry.", sizeof one.why);
    } else if (quick) {
      one.stopped = true;
      strlcpy(one.why, "The robot kept crashing as it started, so none run until it restarts.", sizeof one.why);
    }
  }
  if (store) kept.end();
}

void switchedOff(const String& list) {
  std::lock_guard<std::mutex> hold(lock);
  offKnown = true;
  if (list == offList) return;
  offList = list;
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

void tick() {
  static uint32_t lookedAt = 0;
  uint32_t t = millis();
  // Which are off comes from Flash: waited for a little, so one switched off doesn't run as it starts.
  if (!total || t - lookedAt < 100 || (!offKnown && t < 20000)) return;
  lookedAt = t;
  int running = 0;
  for (int i = 0; i < total; i++) {
    One& one = all[i];
    bool off;
    {
      std::lock_guard<std::mutex> hold(lock);
      off = offNow(one.its->id);
    }
    if (off != one.off) one.off = off, changedNow = true;
    if (one.task && one.gone) {
      std::lock_guard<std::mutex> hold(lock);
      one.task = nullptr;
      one.news.clear();
      changedNow = true;
    }
    if (one.task && one.calling && !one.inside && int32_t(t - one.waited) > int32_t(NEVER_WAITS_MS) && !one.stopped && !one.leave) {
      one.stopped = true;
      strlcpy(one.why, "It ran 5 seconds without bot_wait(). Add one, or turn it on again to retry.", sizeof one.why);
      changedNow = true;
    }
    if (one.task && (one.off || one.stopped)) {
      if (!one.leave) {
        one.leave = true;
        one.waited = t;
      } else if (int32_t(t - one.waited) > 1000) {
        // It never came to a bot_ function to stop at: cut off, but never inside one (it could hold a lock).
        vTaskSuspend(one.task);
        if (one.inside || one.gone) {
          vTaskResume(one.task);
        } else {
          vTaskDelete(one.task);
          std::lock_guard<std::mutex> hold(lock);
          one.task = nullptr;
          one.news.clear();
          changedNow = true;
        }
      }
    }
    if (one.task) running++;
  }
  for (int i = 0; i < total && running < MOST; i++) {
    One& one = all[i];
    if (one.task || one.off || one.stopped) continue;
    startOne(one);
    running++;
  }
}

void touched(bot_touch how) { tellAll(News::Touch, "", "", how, 0); }
void state(bot_state to, bot_state from) { tellAll(News::State, "", "", to, from); }
void person(const char* name, bool here) { tellAll(News::Person, name, "", here, 0); }
void heard(const String& words) { tellAll(News::Heard, words, "", 0, 0); }
void card(const String& name) { tellAll(News::Card, name, "", 0, 0); }
void news(const String& title, const String& text) { tellAll(News::Shown, title, text, 0, 0); }

bool run(const char* id, const String& words) {
  std::lock_guard<std::mutex> hold(lock);
  for (int i = 0; i < total; i++) {
    One& one = all[i];
    if (strcmp(one.its->id, id) || !one.task || !one.its->run) continue;
    News news;
    news.what = News::Run;
    news.a = words;
    one.news.push_back(std::move(news));
    return true;
  }
  return false;
}

int count() { return total; }

bool changed() {
  std::lock_guard<std::mutex> hold(lock);
  bool was = changedNow;
  changedNow = false;
  return was;
}

void describe(JsonArray list) {
  std::lock_guard<std::mutex> hold(lock);
  for (int i = 0; i < total && i < 24; i++) {
    One& one = all[i];
    JsonObject o = list.add<JsonObject>();
    o["id"] = one.its->id;
    o["code"] = one.its->code;
    o["state"] = one.off ? "off" : one.stopped ? "stopped" : one.task ? "on" : "waiting";
    if (one.stopped && one.why[0]) o["why"] = String(one.why);
    if (one.its->run) o["run"] = true;
    if (one.log[0] && measureJson(list) < 3200) o["log"] = String(one.log);  // a signal holds 4,000 characters
  }
}
}  // namespace Behaviors

// --- flashbot.h ------------------------------------------------------------------------------------

using Behaviors::Ask;

#define ASKED(...)        \
  One* one = stepIn();    \
  int did = asking(__VA_ARGS__); \
  stepOut(one);           \
  return did

extern "C" {

int bot_face(const char* name, float seconds) { ASKED(Ask::Face, name, "", seconds); }
int bot_look(float right, float up) { ASKED(Ask::Look, "", "", right, up); }
int bot_home(void) { ASKED(Ask::Home); }
int bot_lights(bot_glow how, uint32_t colour, float seconds) { ASKED(Ask::Lights, "", "", seconds, how, colour); }
int bot_beep(void) { ASKED(Ask::Beep); }
int bot_tune(int which) { ASKED(Ask::Tune, "", "", which); }
int bot_show(const char* title, const char* text) { ASKED(Ask::Show, title, text); }
int bot_picture(const char* art, const char* colours, float seconds) { ASKED(Ask::Picture, art, colours, seconds); }
int bot_press(const char* button) { ASKED(Ask::Press, button); }
int bot_wake(void) { ASKED(Ask::Wake); }
int bot_sleep(void) { ASKED(Ask::Sleep); }

int bot_say(const char* words) {
  One* one = stepIn();
  int did = 0;
  {
    std::lock_guard<std::mutex> hold(lock);
    // One line at a time: said now, it counts as talking until the robot says otherwise.
    if (words && *words && !sensed.talking && !sensed.held && asks.size() < MOST_ASKS) {
      Ask ask;
      ask.what = Ask::Say;
      ask.a = words;
      asks.push_back(std::move(ask));
      sensed.talking = true;
      did = 1;
    }
  }
  stepOut(one);
  return did;
}

int bot_ask(const char* question) {
  One* one = stepIn();
  int did = 0;
  if (question && *question && (!askedAt || millis() - askedAt > ASK_EVERY_MS)) {
    did = asking(Ask::Flash, question);
    if (did) askedAt = millis() | 1;
  }
  stepOut(one);
  return did;
}

bot_state bot_doing(void) { return now().state; }
int bot_talking(void) { return now().talking; }
int bot_touched(void) { return now().touched; }
int bot_sees(float* right, float* up) {
  Behaviors::Senses s = now();
  if (right) *right = s.right;
  if (up) *up = s.up;
  return s.sees;
}
int bot_sees_person(const char* name) { return named(now().who, name); }
void bot_tilt(float* x, float* y, float* z) {
  Behaviors::Senses s = now();
  if (x) *x = s.x;
  if (y) *y = s.y;
  if (z) *z = s.z;
}
int bot_light(void) { return now().light; }
int bot_battery(void) { return now().battery; }
int bot_charging(void) { return now().charging; }
int bot_clock(int* hour, int* minute) {
  Behaviors::Senses s = now();
  if (hour) *hour = s.hour < 0 ? 0 : s.hour;
  if (minute) *minute = s.minute;
  return s.hour >= 0;
}
float bot_seconds(void) { return millis() / 1000.0f; }
int bot_random(int low, int high) {
  if (high <= low) return low;
  return low + int(esp_random() % (uint32_t(high) - uint32_t(low) + 1));
}

void bot_wait(float seconds) {
  One* one = stepIn();
  uint32_t from = millis(), ms = seconds > 0 ? uint32_t(fminf(seconds, 86400) * 1000) : 0;
  // In short waits, so one asked to stop does so soon.
  do {
    vTaskDelay(pdMS_TO_TICKS(10));
    if (one) one->waited = millis();
  } while (millis() - from < ms && !(one && one->leave));
  stepOut(one);
}

void bot_log(const char* format, ...) {
  One* one = stepIn();
  char line[80];
  va_list args;
  va_start(args, format);
  vsnprintf(line, sizeof line, format, args);
  va_end(args);
  Serial.printf("[%s] %s\n", one ? one->its->id : "?", line);
  if (one) {
    std::lock_guard<std::mutex> hold(lock);
    if (strcmp(one->log, line)) {
      strlcpy(one->log, line, sizeof one->log);
      changedNow = true;
    }
  }
  stepOut(one);
}
}
