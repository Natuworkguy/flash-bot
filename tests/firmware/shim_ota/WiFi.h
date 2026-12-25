#pragma once
#include <Arduino.h>
struct WiFiClient {
  template <class... A> void printf(const char*, A...) {}
  int read(uint8_t*, size_t) { return 0; }
  int available() { return 0; }
  bool connected() { return false; }
  void flush() {}
};
