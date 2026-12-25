// A screen that keeps the words drawn on it.
#pragma once
#include <Arduino.h>
#include <vector>
enum class textdatum_t { middle_center };
namespace fonts {
inline int FreeSansBold12pt7b, FreeSans9pt7b;
}
struct M5Canvas {
  std::vector<std::string> words;
  void fillScreen(uint16_t) { words.clear(); }
  void fillSmoothRoundRect(int, int, int, int, int, uint16_t) {}
  void setTextDatum(textdatum_t) {}
  void setFont(const int*) {}
  void setTextColor(uint16_t) {}
  int textWidth(const String& s) { return int(s.length()) * 8; }
  void drawString(const String& s, int, int) { words.push_back(s.c_str()); }
};
