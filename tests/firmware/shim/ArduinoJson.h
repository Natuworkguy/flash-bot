// A list of objects of plain values: all that behaviors.cpp makes of it.
#pragma once
#include <Arduino.h>

#include <map>
#include <memory>
#include <vector>
struct ShimValue {
  std::string v;
  void operator=(const char* s) { v = s; }
  void operator=(const String& s) { v = s.c_str(); }
  void operator=(uint32_t n) { v = std::to_string(n); }
  void operator=(bool b) { v = b ? "true" : "false"; }
};
struct JsonObject {
  std::shared_ptr<std::map<std::string, ShimValue>> m = std::make_shared<std::map<std::string, ShimValue>>();
  ShimValue& operator[](const char* key) { return (*m)[key]; }
};
struct JsonArray {
  std::shared_ptr<std::vector<JsonObject>> l = std::make_shared<std::vector<JsonObject>>();
  template <class T> T add() { l->emplace_back(); return l->back(); }
};
inline size_t measureJson(const JsonArray& list) {
  size_t n = 2;
  for (auto& o : *list.l)
    for (auto& [k, v] : *o.m) n += k.size() + v.v.size() + 6;
  return n;
}
