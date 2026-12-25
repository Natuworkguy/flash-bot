#pragma once
#include <Arduino.h>
constexpr int U_FLASH = 0;
struct FakeUpdate {
  bool begin(size_t, int) { return true; }
  size_t write(uint8_t*, size_t n) { return n; }
  bool end(bool) { return true; }
  void abort() {}
  const char* errorString() { return ""; }
};
inline FakeUpdate Update;
