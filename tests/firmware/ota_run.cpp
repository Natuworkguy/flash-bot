// Runs src/ota.cpp as the robot's main loop would, following the orders on its input, a line each: the clock moved on,
// what the computer says as it gets new firmware ready, a tap. "show" says what its screen shows. For
// test_update_wait.py.
#include <iostream>
#include <sstream>

#include "link.h"
#include "ota.h"
#include "screen.h"

uint16_t Screen::bg() { return 0; }
bool Link::post(const char*, JsonDocument&, JsonDocument&, uint32_t) { return true; }
bool Link::fetch(HTTPClient&, const String&, uint32_t) { return false; }

int main() {
  M5Canvas canvas;
  std::string line;
  while (std::getline(std::cin, line)) {
    std::istringstream in(line);
    std::string what, state, step;
    in >> what;
    if (what == "wait") {
      int seconds;
      in >> seconds;
      // A frame at a time, as its loop asks.
      for (uint32_t until = millis() + seconds * 1000; millis() < until; delay(100)) Ota::active();
    } else if (what == "tick") {
      int ms;
      in >> ms;
      delay(ms);
    } else if (what == "asked") Ota::asked();
    else if (what == "tap") Ota::hide();
    else if (what == "pull") Ota::pull("/api/device-file?k=1", "1");
    else if (what == "progress") {
      int percent;
      in >> state >> percent;
      std::getline(in >> std::ws, step);
      Ota::progress(state.c_str(), step.c_str(), percent);
    } else if (what == "show") {
      printf("%s|%s", Ota::active() ? "active" : "face", Ota::coming() ? "coming" : "nothing");
      if (Ota::active()) {
        Ota::draw(canvas, 0);
        for (auto& w : canvas.words) printf("|%s", w.c_str());
      }
      printf("\n");
    }
  }
}
