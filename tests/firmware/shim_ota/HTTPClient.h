#pragma once
#include <WiFi.h>
struct HTTPClient {
  int getSize() { return 0; }
  WiFiClient* getStreamPtr() { return nullptr; }
  void end() {}
};
