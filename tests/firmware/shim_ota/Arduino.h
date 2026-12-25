// Just enough of the robot's own system, on this computer, to run src/ota.cpp in a test: its strings and a clock the
// test moves. Nothing here receives firmware: only the waiting for it, and what its screen says meanwhile, is run.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

using std::max;
using std::min;

class String {
 public:
  String(const char* s = "") : s_(s ? s : "") {}
  String(const std::string& s) : s_(s) {}
  explicit String(int n) : s_(std::to_string(n)) {}
  const char* c_str() const { return s_.c_str(); }
  size_t length() const { return s_.size(); }
  int indexOf(const String& what) const { return found(s_.find(what.s_)); }
  int indexOf(char c, int from = 0) const { return found(s_.find(c, from)); }
  bool startsWith(const char* what) const { return s_.rfind(what, 0) == 0; }
  String substring(int from) const { return s_.substr(from); }
  String substring(int from, int to) const { return s_.substr(from, to - from); }
  void remove(int at) { s_.erase(at); }
  void trim() {
    size_t a = s_.find_first_not_of(' '), b = s_.find_last_not_of(' ');
    s_ = a == std::string::npos ? "" : s_.substr(a, b - a + 1);
  }
  String& operator+=(const char* more) { s_ += more; return *this; }
  bool operator==(const char* o) const { return s_ == o; }
  friend String operator+(const String& a, const String& b) { return a.s_ + b.s_; }

 private:
  static int found(size_t at) { return at == std::string::npos ? -1 : int(at); }
  std::string s_;
};

inline uint32_t shimNow = 20000;  // up a while already
inline uint32_t millis() { return shimNow; }
inline void delay(uint32_t ms) { shimNow += ms; }
inline size_t strlcpy(char* out, const char* in, size_t room) { snprintf(out, room, "%s", in); return strlen(in); }

struct portMUX_TYPE {};
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(lock) (void)(lock)
#define portEXIT_CRITICAL(lock) (void)(lock)
inline void vTaskDelete(void*) {}
inline int xTaskCreatePinnedToCore(void (*)(void*), const char*, uint32_t, void*, int, void*, int) { return 1; }
