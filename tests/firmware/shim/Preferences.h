#pragma once
#include <set>
#include <string>
inline std::set<std::string> shimKept;  // what a restart keeps
class Preferences {
 public:
  bool begin(const char*, bool) { return true; }
  void end() {}
  bool isKey(const char* key) { return shimKept.count(key); }
  void putBool(const char* key, bool) { shimKept.insert(key); }
  void remove(const char* key) { shimKept.erase(key); }
};
