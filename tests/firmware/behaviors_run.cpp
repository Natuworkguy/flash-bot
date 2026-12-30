// Runs the behaviors built in beside it, as the robot's main loop would, following the orders on its input, a line
// each, and saying what they asked for and how they are. For test_behaviors.py.
#include <iostream>
#include <sstream>

#include "behavior/core.h"
#include "esp_heap_caps.h"

static const char* ASKS[] = {"face", "look", "home", "lights", "say", "beep", "tune", "show", "picture", "flash", "press", "wake", "sleep"};
static Behaviors::Senses sensed;

static void loopFor(int ms) {
  uint32_t from = millis();
  while (millis() - from < uint32_t(ms)) {
    Behaviors::Ask a;
    while (Behaviors::next(a))
      printf("asked %s|%s|%s|%g|%g|%x\n", ASKS[a.what], a.a.c_str(), a.b.c_str(), a.x, a.y, (unsigned)a.n);
    Behaviors::doJobs();
    Behaviors::tick();
    usleep(2000);
  }
  fflush(stdout);
}

int main(int argc, char** argv) {
  std::string line, crashed = argc > 1 ? argv[1] : "";
  Behaviors::begin(crashed.c_str(), argc > 2 ? atoi(argv[2]) : 0);
  while (std::getline(std::cin, line)) {
    std::istringstream in(line);
    std::string what, a;
    in >> what;
    std::getline(in >> std::ws, a);
    if (what == "loop") loopFor(atoi(a.c_str()));
    else if (what == "touch") Behaviors::touched((bot_touch)atoi(a.c_str()));
    else if (what == "run") printf("ran %d\n", Behaviors::run(a.substr(0, a.find(' ')).c_str(), a.substr(a.find(' ') + 1).c_str()));
    else if (what == "off") Behaviors::switchedOff(a.c_str());
    else if (what == "allow") Behaviors::allowed(a.c_str());
    else if (what == "message") Behaviors::message("robot", a.c_str());
    else if (what == "zone") Behaviors::zone((bot_zone)atoi(a.c_str()), 2);
    else if (what == "finger") Behaviors::finger((bot_finger)(a[0] - '0'), atoi(a.c_str() + 2), 7);
    else if (what == "face") Behaviors::faced(a.c_str());
    else if (what == "clock") sensed.hour = atoi(a.c_str()), sensed.minute = atoi(a.c_str() + 3), Behaviors::senses(sensed);
    else if (what == "option") Behaviors::optionChanged(0, a.c_str());
    else if (what == "frame") {
      // As the robot gives the finished picture to one with direct access.
      static uint16_t pixels[4] = {1, 2, 3, 4};
      for (int i = 0; i < Behaviors::count(); i++)
        if (Behaviors::behaviorAt(i)->frame && Behaviors::running(i))
          Behaviors::theirsOnLoop(i, [](void* f) { (*(void (**)(uint16_t*, int, int))f)(pixels, 2, 2); }, (void*)&Behaviors::behaviorAt(i)->frame);
      printf("frame %d %d %d %d\n", pixels[0], pixels[1], pixels[2], pixels[3]);
    }
    else if (what == "forgive") Behaviors::forgive(a.c_str());
    else if (what == "person") Behaviors::person(a.substr(2).c_str(), a[0] == '1');
    else if (what == "who") snprintf(sensed.who, sizeof sensed.who, "%s", a.c_str()), Behaviors::senses(sensed);
    else if (what == "held") sensed.held = a == "1", Behaviors::senses(sensed);
    else if (what == "room") shimRoom = atoi(a.c_str());
    else if (what == "how") {
      JsonArray list;
      Behaviors::describe(list);
      for (auto& o : *list.l) {
        printf("how");
        for (auto& [k, v] : *o.m) if (k != "code") printf(" %s=%s;", k.c_str(), v.v.c_str());
        printf("\n");
      }
    }
    fflush(stdout);
  }
  _exit(0);
}
