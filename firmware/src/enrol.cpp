#include "enrol.h"

#include <ArduinoJson.h>

#include "eyes.h"
#include "screen.h"

namespace {
// Its background: dark grey, or black with Black background on.
inline uint16_t bg() { return Screen::bg(); }
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
const uint16_t DIM = rgb(0x3a, 0x3a, 0x37), TEXT = rgb(0xf5, 0xf4, 0xef);
constexpr int SIDES = 8, CX = 160, CY = 98, RING = 72, OUTER_RING = 90, FACE = 50;
constexpr uint32_t STALE = 1500;   // ms without an update, and it goes
constexpr uint32_t LINGER = 1800;  // ms it stays once finished

portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
struct State {
  bool filled[SIDES * 2];  // the inner ring's eight, then (More angles) the outer's
  int rings, step;         // step: 0 turning, 1 leaning in, 2 leaning back
  int target;
  float x, y;
  bool centre, done;
  char hint[96];
  uint32_t at;
} now{}, shown{};
bool any = false;

// Blends the accent toward the dim ring colour (for the side to turn to next).
uint16_t mix(uint16_t a, uint16_t b) {
  int r = (((a >> 11) & 31) + ((b >> 11) & 31)) / 2, g = (((a >> 5) & 63) + ((b >> 5) & 63)) / 2, bl = ((a & 31) + (b & 31)) / 2;
  return (r << 11) | (g << 5) | bl;
}
}  // namespace

namespace Enrol {

void update(const char* json) {
  JsonDocument d;
  if (deserializeJson(d, json)) return;
  State s{};
  JsonArray f = d["filled"].as<JsonArray>();
  s.rings = constrain(d["rings"] | 1, 1, 2);
  for (int i = 0; i < SIDES * 2; i++) s.filled[i] = i < (int)f.size() && (f[i] | false);
  String step = d["step"] | "turn";
  s.step = step == "closer" ? 1 : step == "further" ? 2 : 0;
  s.target = d["target"] | -1;
  s.x = d["at"][0] | 0.0f;
  s.y = d["at"][1] | 0.0f;
  s.centre = d["centre"] | false;
  s.done = d["done"] | false;
  strlcpy(s.hint, s.done ? ((d["stopped"] | false) ? "Stopped." : "Got it.") : (d["hint"] | ""), sizeof s.hint);
  s.at = millis();
  portENTER_CRITICAL(&lock);
  now = s;
  any = true;
  portEXIT_CRITICAL(&lock);
}

void stopping() {
  portENTER_CRITICAL(&lock);
  strlcpy(now.hint, "Stopping...", sizeof now.hint);
  now.done = true;
  now.at = millis();
  portEXIT_CRITICAL(&lock);
}

bool active() {
  portENTER_CRITICAL(&lock);
  bool on = any && millis() - now.at < (now.done ? LINGER : STALE);
  portEXIT_CRITICAL(&lock);
  return on;
}

void draw(M5Canvas& c, uint16_t accent) {
  portENTER_CRITICAL(&lock);
  shown = now;
  portEXIT_CRITICAL(&lock);
  // What it sees behind it (dimmed, the faces boxed), so you can see yourself in it; else plain.
  bool picture = Camera::preview(c, accent);
  if (!picture) c.fillScreen(bg());
  else c.fillRect(0, 196, 320, 44, bg());  // under the words, so they read whatever is behind
  // The ring: the person's right is the screen's right (it faces them), up is up.
  const float step = 2 * PI / SIDES, gap = 0.16f;
  for (int i = 0; i < SIDES * shown.rings; i++) {
    uint16_t colour = shown.filled[i] ? accent : (i == shown.target ? mix(accent, DIM) : DIM);
    int k = i % SIDES, r = i < SIDES ? RING : OUTER_RING;
    // fillArc takes degrees clockwise from the screen's right; the ring goes counter-clockwise.
    float a0 = -(k + .5f) * step + gap, a1 = -(k - .5f) * step - gap;
    float d0 = a0 * 180 / PI, d1 = a1 * 180 / PI;
    while (d0 < 0) d0 += 360, d1 += 360;
    c.fillArc(CX, CY, r + 5, r - 5, d0, d1, colour);
  }
  // The face's circle: bigger to lean in, smaller to lean back.
  c.drawCircle(CX, CY, shown.step == 1 ? FACE + 12 : shown.step == 2 ? FACE - 12 : FACE, shown.step ? TEXT : DIM);
  // The arrow to turn by, once it has the straight-on look (longer for the outer ring's bigger turns).
  if (shown.centre && shown.target >= 0 && !shown.done && shown.step == 0) {
    float a = (shown.target % SIDES) * step, ux = cosf(a), uy = -sinf(a), px = -uy, py = ux;
    float reach = shown.target >= SIDES ? 38 : 30;
    float tx = CX + ux * reach, ty = CY + uy * reach, bx = CX - ux * 22, by = CY - uy * 22;
    c.drawWideLine(bx, by, tx, ty, 7, TEXT);
    c.drawWideLine(tx, ty, tx - ux * 16 + px * 14, ty - uy * 16 + py * 14, 7, TEXT);
    c.drawWideLine(tx, ty, tx - ux * 16 - px * 14, ty - uy * 16 - py * 14, 7, TEXT);
  }
  // Where the head points now.
  float dx = constrain(shown.x, -1.3f, 1.3f) * FACE, dy = -constrain(shown.y, -1.3f, 1.3f) * FACE;
  c.fillSmoothCircle(CX + dx, CY + dy, 7, accent);
  // What to do, in up to two lines that fit the screen (the second cut short with "..." if it must be).
  c.setFont(&fonts::FreeSans9pt7b);
  c.setTextDatum(textdatum_t::middle_center);
  c.setTextColor(TEXT);
  const int room = 300;
  String text = shown.hint, lines[2];
  int at = 0, n = 0;
  while (n < 2 && at < (int)text.length()) {
    String line;
    while (at < (int)text.length()) {
      int next = text.indexOf(' ', at);
      if (next < 0) next = text.length();
      String tried = line.length() ? line + " " + text.substring(at, next) : text.substring(at, next);
      if (c.textWidth(tried) > room && line.length()) break;
      line = tried;
      at = next + 1;
    }
    while (line.length() > 1 && c.textWidth(line) > room) line.remove(line.length() - 1);  // one long word
    lines[n++] = line;
  }
  if (at < (int)text.length() && n == 2) {
    while (lines[1].length() && c.textWidth(lines[1] + "...") > room) lines[1].remove(lines[1].length() - 1);
    lines[1] += "...";
  }
  for (int i = 0; i < n; i++) c.drawString(lines[i], 160, n == 1 ? 214 : 205 + i * 20);
  // How to stop, small, top right.
  if (!shown.done) {
    c.setTextDatum(textdatum_t::top_right);
    c.setTextColor(rgb(0x8a, 0x87, 0x80));
    c.drawString("Tap to stop", 312, 6);
  }
}
}  // namespace Enrol
