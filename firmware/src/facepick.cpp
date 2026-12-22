#include "facepick.h"

#include <ArduinoJson.h>

#include "screen.h"

namespace {
// Its background: dark grey, or black with Black background on.
inline uint16_t bg() { return Screen::bg(); }
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
const uint16_t CARD = rgb(0x30, 0x30, 0x2e), TEXT = rgb(0xf5, 0xf4, 0xef),
               SUB = rgb(0xa9, 0xa6, 0x9d);
constexpr float IDLE_CLOSE = 20;  // seconds untouched, and it closes itself
constexpr int ROW_X = 10, ROW_W = 300, ROW_H = 36, ROW_GAP = 4, ROWS_Y = 46, MOST_PEOPLE = 3;
constexpr int MORE_Y = 210;

portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
String known[MOST_PEOPLE], ownerName;
int knownCount = 0;
bool on = false, fresh = false, more = false;
float touchedAt = 0;

bool inside(const m5::touch_detail_t& t, int x, int y, int w, int h) { return t.x >= x && t.x < x + w && t.y >= y && t.y < y + h; }

// A row's name, cut to fit with "..." when it must be.
String fitted(M5Canvas& c, String s, int room) {
  if (c.textWidth(s) <= room) return s;
  while (s.length() && c.textWidth(s + "...") > room) s.remove(s.length() - 1);
  return s + "...";
}
}  // namespace

namespace FacePick {

bool active() { return on; }

void open() {
  on = fresh = true;
  more = false;
}

void close() { on = false; }

void people(const char* json) {
  JsonDocument d;
  if (deserializeJson(d, json)) return;
  String owner = d["owner"] | "";
  String names[MOST_PEOPLE];
  int n = 0;
  // Its owner first, then the others as the computer lists them.
  if (owner.length()) names[n++] = owner;
  for (JsonVariant v : d["people"].as<JsonArray>()) {
    String name = v | "";
    if (!name.length() || name == owner) continue;
    if (n >= MOST_PEOPLE) break;
    names[n++] = name;
  }
  portENTER_CRITICAL(&lock);
  for (int i = 0; i < MOST_PEOPLE; i++) known[i] = i < n ? names[i] : String();
  knownCount = n;
  ownerName = owner;
  portEXIT_CRITICAL(&lock);
}

bool hasOwner() { return ownerName.length() > 0; }

Choice update(M5Canvas& c, const m5::touch_detail_t& t, float now, uint16_t accent) {
  Choice choice;
  if (fresh) {
    fresh = false;  // the tap that opened it isn't a pick
    touchedAt = now;
  }
  if (t.wasPressed()) touchedAt = now;
  if (now - touchedAt > IDLE_CLOSE) {
    on = false;
    choice.kind = Choice::Cancel;
    return choice;
  }
  portENTER_CRITICAL(&lock);
  String names[MOST_PEOPLE];
  int n = knownCount;
  for (int i = 0; i < n; i++) names[i] = known[i];
  String owner = ownerName;
  portEXIT_CRITICAL(&lock);

  if (t.wasClicked()) {
    if (inside(t, 264, 0, 56, 44)) {
      on = false;
      choice.kind = Choice::Cancel;
      return choice;
    }
    for (int i = 0; i <= n; i++) {
      if (!inside(t, ROW_X, ROWS_Y + i * (ROW_H + ROW_GAP), ROW_W, ROW_H)) continue;
      if (i < n && names[i] == owner) break;  // its owner's face is the Flash Bot page's alone
      on = false;
      if (i < n) {
        choice.kind = Choice::Person;
        choice.name = names[i];
      } else {
        choice.kind = Choice::New;
      }
      choice.more = more;
      return choice;
    }
    if (inside(t, ROW_X, MORE_Y - 4, ROW_W, 30)) more = !more;
  }

  c.fillScreen(bg());
  c.setTextDatum(textdatum_t::middle_center);
  c.setFont(&fonts::FreeSansBold12pt7b);
  c.setTextColor(TEXT);
  c.drawString("Face ID: who's this?", 150, 22);
  c.fillSmoothCircle(296, 22, 14, CARD);  // close
  c.drawWideLine(291, 17, 301, 27, 2.5f, TEXT);
  c.drawWideLine(301, 17, 291, 27, 2.5f, TEXT);
  c.setFont(&fonts::FreeSans9pt7b);
  for (int i = 0; i <= n; i++) {
    int y = ROWS_Y + i * (ROW_H + ROW_GAP), mid = y + ROW_H / 2;
    c.fillSmoothRoundRect(ROW_X, y, ROW_W, ROW_H, 10, CARD);
    if (i < n) {
      // Their initial in a circle, their name, and whether it's its owner.
      c.fillSmoothCircle(ROW_X + 20, mid, 11, accent);
      c.setTextDatum(textdatum_t::middle_center);
      c.setTextColor(bg());
      c.drawString(names[i].substring(0, 1), ROW_X + 20, mid);
      bool isOwner = names[i] == owner;
      int room = isOwner ? 120 : 240;
      c.setTextDatum(textdatum_t::middle_left);
      c.setTextColor(isOwner ? SUB : TEXT);
      c.drawString(fitted(c, names[i], room), ROW_X + 40, mid);
      if (isOwner) {
        // Its owner: set and added to only on the Flash Bot page.
        c.setTextDatum(textdatum_t::middle_right);
        c.setTextColor(SUB);
        c.drawString("owner: in Flash", ROW_X + ROW_W - 12, mid);
      }
    } else {
      // Someone new: a plus.
      c.drawWideLine(ROW_X + 13, mid, ROW_X + 27, mid, 3, accent);
      c.drawWideLine(ROW_X + 20, mid - 7, ROW_X + 20, mid + 7, 3, accent);
      c.setTextDatum(textdatum_t::middle_left);
      c.setTextColor(TEXT);
      c.drawString("Someone new", ROW_X + 40, mid);
      c.setTextDatum(textdatum_t::middle_right);
      c.setTextColor(SUB);
      c.drawString("says your name", ROW_X + ROW_W - 12, mid);
    }
  }
  // More angles: a small switch.
  int sx = ROW_X + 4, sy = MORE_Y;
  c.fillSmoothRoundRect(sx, sy, 36, 20, 10, more ? accent : CARD);
  c.fillSmoothCircle(more ? sx + 26 : sx + 10, sy + 10, 7, TEXT);
  c.setTextDatum(textdatum_t::middle_left);
  c.setTextColor(more ? TEXT : SUB);
  c.drawString("More angles (about a minute)", sx + 46, sy + 10);
  return choice;
}
}  // namespace FacePick
