#pragma once
struct ShimAny {
  template <class T> void operator=(const T&) {}
};
struct JsonDocument {
  ShimAny operator[](const char*) { return {}; }
};
