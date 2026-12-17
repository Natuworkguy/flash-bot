#include "ring.h"

#include "link.h"
#include "look.h"
#include "voice.h"

using namespace Look;

namespace Ring {
namespace {
String id, title, kind;
int count = 0;
bool on = false;
int pressed = -1;  // 0 Stop, 1 Snooze: shown pressed a moment
uint32_t pressedAt = 0;
constexpr int KEYS_Y = H - EDGE - PILL_H;

int stopW(M5Canvas& c) { return pillWidth(c, "Stop"); }

// Stop or snooze it in Flash, which tells every other device; quiet here at once.
void act(const char* what) {
  JsonDocument body, out;
  body["name"] = "clock-act";
  body["arg"] = what;
  body["id"] = id;
  if (!strcmp(what, "snooze")) body["minutes"] = 9;
  on = false;
  Voice::stopRinging();
  Link::post("/api/command", body, out, 8000);
}

M5Canvas* sizing = nullptr;  // the canvas last drawn, to measure the buttons for a touch
}  // namespace

void heard(const String& ringId, const String& ringTitle, const String& ringKind, int n) {
  if (n <= 0) {
    if (on) Voice::stopRinging();  // stopped on the phone, the watch or the computer
    on = false;
    count = 0;
    return;
  }
  bool fresh = !on || ringId != id;
  id = ringId;
  title = ringTitle.length() ? ringTitle : String(ringKind == "alarm" ? "Alarm" : "Timer");
  kind = ringKind;
  count = n;
  on = true;
  if (fresh) Voice::ring();
}

bool active() { return on; }

bool touch(const m5::touch_detail_t& t) {
  if (!on) return false;
  if (!t.wasClicked() && !t.wasPressed()) return true;  // its screen: nothing behind it gets them
  if (!t.wasClicked()) return true;
  int x = t.x, y = t.y;
  if (y < KEYS_Y - 8 || y > KEYS_Y + PILL_H + 8) return true;
  int w = sizing ? stopW(*sizing) : 96;
  if (x >= EDGE && x <= EDGE + w) {
    pressed = 0;
    act("stop");
  } else if (x > EDGE + w + GAP / 2) {
    pressed = 1;
    act("snooze");
  }
  pressedAt = millis();
  return true;
}

void quieted() {
  if (on) act("stop");
}

void draw(M5Canvas& c, uint16_t accent, float now) {
  sizing = &c;
  c.fillScreen(BG);
  Look::title(c, kind == "alarm" ? "Alarm" : "Time's up", accent);
  // Its name, large, over two lines at most.
  c.setFont(&fonts::FreeSansBold12pt7b);
  int end = words(c, title, EDGE, 84, W - 2 * EDGE, TEXT, 2, 30);
  c.setFont(&fonts::FreeSans9pt7b);
  // A dot that beats while it rings, then how many more ring with it.
  float beat = 0.5f + 0.5f * sinf(now * 6.0f);
  c.fillSmoothCircle(EDGE + 5, end + 34, 3 + 2 * beat, accent);
  String more = count > 1 ? "Ringing, and " + String(count - 1) + " more" : String("Ringing");
  text(c, more, EDGE + 18, end + 34, &fonts::FreeSans9pt7b, SUB);
  // Stop, then Snooze beside it, lined up with the words.
  bool held = millis() - pressedAt < 200;
  int ws = stopW(c), wz = pillWidth(c, "Snooze");
  pill(c, "Stop", EDGE, KEYS_Y, ws, accent, true, held && pressed == 0);
  pill(c, "Snooze", EDGE + ws + GAP, KEYS_Y, wz, accent, false, held && pressed == 1);
}
}  // namespace Ring
