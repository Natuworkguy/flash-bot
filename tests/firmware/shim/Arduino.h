// Just enough of the robot's own system, on this computer, to run src/behaviors.cpp in a test: its strings, its clock
// and its tasks (threads here).
#pragma once
#include <pthread.h>
#include <strings.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

class String {
 public:
  String(const char* s = "") : s_(s ? s : "") {}
  String(const std::string& s) : s_(s) {}
  const char* c_str() const { return s_.c_str(); }
  size_t length() const { return s_.size(); }
  int indexOf(const String& what) const { auto at = s_.find(what.s_); return at == std::string::npos ? -1 : int(at); }
  bool operator==(const String& o) const { return s_ == o.s_; }
  bool equalsIgnoreCase(const String& o) const { return !strcasecmp(s_.c_str(), o.s_.c_str()); }
  friend String operator+(const String& a, const String& b) { return a.s_ + b.s_; }

 private:
  std::string s_;
};

inline uint32_t millis() {
  using namespace std::chrono;
  static const auto from = steady_clock::now();
  return uint32_t(duration_cast<milliseconds>(steady_clock::now() - from).count()) + 20000;  // up a while already
}
inline uint32_t micros() { return millis() * 1000; }
#define RTC_NOINIT_ATTR
#define ESP_PLATFORM_SHIM 1
template <class T, class L, class H> T constrain(T v, L low, H high) { return v < low ? T(low) : v > high ? T(high) : v; }
using std::max;
using std::min;
inline uint32_t esp_random() { return uint32_t(random()) * 2u + (random() & 1); }
struct FakeSerial {
  void printf(const char*, ...) {}
};
inline FakeSerial Serial;
inline size_t strlcpy(char* out, const char* in, size_t room) { snprintf(out, room, "%s", in); return strlen(in); }

using TaskHandle_t = pthread_t*;
constexpr int pdPASS = 1;
#define pdMS_TO_TICKS(ms) (ms)
inline pthread_t shimMain;
inline thread_local TaskHandle_t shimMe = &shimMain;
inline TaskHandle_t xTaskGetCurrentTaskHandle() { return shimMe; }
struct ShimStart {
  void (*run)(void*);
  void* arg;
  TaskHandle_t me;
};
inline int xTaskCreatePinnedToCore(void (*run)(void*), const char*, uint32_t, void* arg, int, TaskHandle_t* out, int) {
  auto* made = new pthread_t;
  if (out) *out = made;
  auto* start = new ShimStart{run, arg, made};
  return pthread_create(made, nullptr, [](void* p) -> void* {
    ShimStart s = *(ShimStart*)p;
    delete (ShimStart*)p;
    pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, nullptr);
    shimMe = s.me;
    s.run(s.arg);
    return nullptr;
  }, start) ? 0 : pdPASS;
}
inline void vTaskDelete(TaskHandle_t task) {
  if (task) pthread_cancel(*task);
  else pthread_exit(nullptr);
}
inline void vTaskSuspend(TaskHandle_t) {}
inline void vTaskResume(TaskHandle_t) {}
inline void vTaskDelay(uint32_t ms) { usleep(ms * 1000); }
