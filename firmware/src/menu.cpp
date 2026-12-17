#include "menu.h"

#include "look.h"

namespace {
using Look::rgb;
const uint16_t BG = Look::BG, CARD = Look::RAISED, CARD_DOWN = Look::PRESSED;
const uint16_t TEXT = Look::TEXT, DIM = Look::DIM;
constexpr float IDLE_CLOSE = 12;  // seconds untouched, and it closes itself
constexpr float WARN = 4;         // the last seconds of that, shown as a bar running out

// What is on it: two big buttons along the top (talk to it, put it to sleep), then six smaller ones,
// three across, each its icon on a circle of its own colour.
enum class Tile { Talk, Sleep, Keep, Home, FaceId, ScreenOff, Update, Restart };
struct Spot { int x, y, w, h; };
constexpr Spot TALK{10, 40, 176, 56}, SLEEP{192, 40, 118, 56};
constexpr int GRID_X = 10, GRID_Y = 102, CELL_W = 96, CELL_H = 62, CELL_GAP = 6;
const Tile SMALL[] = {Tile::Keep, Tile::Home, Tile::FaceId, Tile::ScreenOff, Tile::Update, Tile::Restart};
bool faceShown = true;

int smallTiles(Tile* out) {
  int n = 0;
  for (Tile tile : SMALL)
    if (tile != Tile::FaceId || faceShown) out[n++] = tile;
  return n;
}
Spot cell(int i) {
  return {GRID_X + (i % 3) * (CELL_W + CELL_GAP), GRID_Y + (i / 3) * (CELL_H + CELL_GAP), CELL_W, CELL_H};
}

bool on = false;
float touchedAt = 0, openedAt = 0;
bool fresh = false;
int battery = -1;
bool charging = false, online = true;
String clockText;

bool inside(const m5::touch_detail_t& t, const Spot& s) { return t.x >= s.x && t.x < s.x + s.w && t.y >= s.y && t.y < s.y + s.h; }

void text(M5Canvas& c, const String& s, int x, int y, const lgfx::IFont* font, uint16_t colour, float size = 1,
          textdatum_t datum = textdatum_t::middle_center) {
  c.setFont(font);
  c.setTextSize(size);
  c.setTextDatum(datum);
  c.setTextColor(colour);
  c.drawString(s, x, y);
  c.setTextSize(1);
}

uint16_t tint(Tile tile, bool kept, uint16_t accent) {
  switch (tile) {
    case Tile::Talk: return accent;
    case Tile::Sleep: return rgb(0x6e, 0x7b, 0xf2);
    case Tile::Keep: return kept ? rgb(0xf2, 0xb6, 0x4c) : rgb(0x9b, 0x7b, 0xff);
    case Tile::Home: return rgb(0x2b, 0xb3, 0xa3);
    case Tile::FaceId: return rgb(0x62, 0xc0, 0x73);
    case Tile::ScreenOff: return rgb(0x7d, 0x7a, 0x74);
    case Tile::Update: return rgb(0x3f, 0x9f, 0xf2);
    case Tile::Restart: return rgb(0xe5, 0x6a, 0x4d);
  }
  return accent;
}

const char* label(Tile tile, bool kept) {
  switch (tile) {
    case Tile::Talk: return "Talk to me";
    case Tile::Sleep: return "Sleep";
    case Tile::Keep: return kept ? "Let it wake" : "Keep asleep";
    case Tile::Home: return "Look home";
    case Tile::FaceId: return "Face ID";
    case Tile::ScreenOff: return "Screen off";
    case Tile::Update: return "Update";
    case Tile::Restart: return "Restart";
  }
  return "";
}

// Its icon, in FG, centred on CX, CY, S times the size it was drawn at (about 32 across); BG is what
// is behind it, for the cut-outs.
void icon(M5Canvas& c, Tile tile, float cx, float cy, float s, uint16_t fg, uint16_t bg, bool kept) {
  auto P = [&](float v) { return v * s; };
  switch (tile) {
    case Tile::Sleep:
      c.fillSmoothCircle(cx - P(2), cy, P(13), fg);
      c.fillSmoothCircle(cx + P(5), cy - P(5), P(11), bg);
      break;
    case Tile::Keep:
      if (kept) {  // a sun: let it wake
        c.fillSmoothCircle(cx, cy, P(7), fg);
        for (int i = 0; i < 8; i++) {
          float a = i * 0.785f;
          c.drawWideLine(cx + cosf(a) * P(11), cy + sinf(a) * P(11), cx + cosf(a) * P(15), cy + sinf(a) * P(15), P(2.6f), fg);
        }
      } else {  // a moon with a padlock
        c.fillSmoothCircle(cx - P(4), cy - P(2), P(12), fg);
        c.fillSmoothCircle(cx + P(2), cy - P(7), P(10), bg);
        c.fillSmoothRoundRect(cx + P(1), cy + P(2), P(15), P(12), P(2), fg);
        c.drawWideLine(cx + P(4.5f), cy + P(2), cx + P(4.5f), cy - P(3), P(2.2f), fg);
        c.drawWideLine(cx + P(12.5f), cy + P(2), cx + P(12.5f), cy - P(3), P(2.2f), fg);
        c.drawWideLine(cx + P(4.5f), cy - P(3), cx + P(12.5f), cy - P(3), P(2.2f), fg);
      }
      break;
    case Tile::Talk:  // a speech bubble
      c.fillSmoothRoundRect(cx - P(16), cy - P(12), P(32), P(22), P(8), fg);
      c.fillTriangle(cx - P(8), cy + P(8), cx - P(1), cy + P(8), cx - P(10), cy + P(16), fg);
      for (int i = -1; i <= 1; i++) c.fillSmoothCircle(cx + i * P(8), cy - P(1), P(2.2f), bg);
      break;
    case Tile::Home:  // a little house
      c.fillTriangle(cx - P(15), cy - P(1), cx, cy - P(14), cx + P(15), cy - P(1), fg);
      c.fillRect(cx - P(10), cy - P(1), P(20), P(14), fg);
      c.fillSmoothRoundRect(cx - P(3.5f), cy + P(4), P(7), P(9), P(2), bg);
      break;
    case Tile::Update:  // an arrow down into a tray
      c.drawWideLine(cx, cy - P(14), cx, cy + P(2), P(3.4f), fg);
      c.fillTriangle(cx - P(8), cy - P(1), cx + P(8), cy - P(1), cx, cy + P(8), fg);
      c.drawWideLine(cx - P(13), cy + P(6), cx - P(13), cy + P(12), P(3), fg);
      c.drawWideLine(cx - P(13), cy + P(12), cx + P(13), cy + P(12), P(3), fg);
      c.drawWideLine(cx + P(13), cy + P(12), cx + P(13), cy + P(6), P(3), fg);
      break;
    case Tile::Restart:  // a circle arrow
      c.fillArc(cx, cy, P(13), P(9.5f), 40, 330, fg);
      c.fillTriangle(cx + P(9), cy - P(13), cx + P(17), cy - P(4), cx + P(5), cy - P(2), fg);
      break;
    case Tile::FaceId:  // a face in a frame's corners
      for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2) {
          c.drawWideLine(cx + sx * P(14), cy + sy * P(14), cx + sx * P(14), cy + sy * P(8), P(2.6f), fg);
          c.drawWideLine(cx + sx * P(14), cy + sy * P(14), cx + sx * P(8), cy + sy * P(14), P(2.6f), fg);
        }
      c.fillSmoothCircle(cx - P(4.5f), cy - P(3.5f), P(2), fg);
      c.fillSmoothCircle(cx + P(4.5f), cy - P(3.5f), P(2), fg);
      c.fillArc(cx, cy + P(1), P(7.5f), P(5.5f), 20, 160, fg);
      break;
    case Tile::ScreenOff:  // a screen going dark
      c.fillSmoothRoundRect(cx - P(16), cy - P(12), P(32), P(22), P(4), fg);
      c.fillSmoothRoundRect(cx - P(12.5f), cy - P(8.5f), P(25), P(15), P(2), bg);
      c.drawWideLine(cx - P(6), cy + P(15), cx + P(6), cy + P(15), P(3), fg);
      break;
  }
}

// The top line: the time, its Wi-Fi and battery, and the close button.
void header(M5Canvas& c) {
  Look::status(c, clockText, battery, charging, online);
  c.fillSmoothCircle(294, 20, 14, Look::RAISED_2);
  c.drawWideLine(289.5f, 15.5f, 298.5f, 24.5f, 2.4f, TEXT);
  c.drawWideLine(298.5f, 15.5f, 289.5f, 24.5f, 2.4f, TEXT);
}

// How far into its arrival a tile is (each a moment after the last): 0 just opened, 1 in place.
float arrived(float now, int order) {
  float k = constrain((now - openedAt - order * 0.03f) / 0.22f, 0.0f, 1.0f);
  return 1 - (1 - k) * (1 - k) * (1 - k);
}
}  // namespace

namespace Menu {

bool active() { return on; }

void open() {
  on = true;
  fresh = true;
}

void close() { on = false; }

void faceId(bool shown) { faceShown = shown; }

void info(int batteryPercent, bool isCharging, const String& time, bool isOnline) {
  battery = batteryPercent;
  charging = isCharging;
  clockText = time;
  online = isOnline;
}

Pick update(M5Canvas& c, const m5::touch_detail_t& t, float now, uint16_t accent, bool kept) {
  if (fresh) {
    // The hold that opened it isn't a tap on a tile.
    fresh = false;
    touchedAt = openedAt = now;
  }
  if (t.wasPressed()) touchedAt = now;
  if (now - touchedAt > IDLE_CLOSE) {
    on = false;
    return Pick::None;
  }
  Tile small[6];
  int count = smallTiles(small);
  Pick pick = Pick::None;
  if (t.wasClicked()) {
    if (inside(t, Spot{264, 0, 56, 40})) {
      on = false;
      return Pick::None;
    }
    if (inside(t, TALK)) pick = Pick::Talk;
    if (inside(t, SLEEP)) pick = Pick::Sleep;
    for (int i = 0; i < count; i++) {
      if (!inside(t, cell(i))) continue;
      switch (small[i]) {
        case Tile::Keep: pick = kept ? Pick::LetWake : Pick::KeepAsleep; break;
        case Tile::Home: pick = Pick::Home; break;
        case Tile::Restart: pick = Pick::Restart; break;
        case Tile::ScreenOff: pick = Pick::ScreenOff; break;
        case Tile::Update: pick = Pick::Update; break;
        case Tile::FaceId: pick = Pick::FaceId; break;
        default: break;
      }
    }
    if (pick != Pick::None) on = false;
  }
  const bool held = t.isPressed();

  c.fillScreen(BG);
  header(c);
  // Talk to me: the one filled in its eye colour, its bubble on a darker circle.
  {
    int dy = int((1 - arrived(now, 0)) * 10);
    bool down = held && inside(t, TALK);
    uint16_t fill = tint(Tile::Talk, kept, accent), bg = down ? CARD_DOWN : fill, fg = down ? fill : BG;
    c.fillSmoothRoundRect(TALK.x, TALK.y + dy, TALK.w, TALK.h, 20, bg);
    c.fillSmoothCircle(TALK.x + 30, TALK.y + dy + TALK.h / 2, 18, down ? CARD : fg);
    icon(c, Tile::Talk, TALK.x + 30, TALK.y + dy + TALK.h / 2 + 1, 0.62f, down ? fill : bg, down ? CARD : fg, kept);
    Look::text(c, label(Tile::Talk, kept), TALK.x + 58, TALK.y + dy + TALK.h / 2, &fonts::FreeSansBold12pt7b, fg,
               textdatum_t::middle_left, 0.8f);
  }
  // Sleep: a raised module, its moon on a circle of its own colour.
  {
    int dy = int((1 - arrived(now, 1)) * 10);
    bool down = held && inside(t, SLEEP);
    uint16_t bg = down ? CARD_DOWN : CARD, colour = tint(Tile::Sleep, kept, accent);
    c.fillSmoothRoundRect(SLEEP.x, SLEEP.y + dy, SLEEP.w, SLEEP.h, 20, bg);
    c.fillSmoothCircle(SLEEP.x + 28, SLEEP.y + dy + SLEEP.h / 2, 18, colour);
    icon(c, Tile::Sleep, SLEEP.x + 28, SLEEP.y + dy + SLEEP.h / 2, 0.62f, TEXT, colour, kept);
    Look::text(c, label(Tile::Sleep, kept), SLEEP.x + 54, SLEEP.y + dy + SLEEP.h / 2, &fonts::FreeSansBold12pt7b,
               TEXT, textdatum_t::middle_left, 0.8f);
  }
  // The rest, as controls: each its icon on a circle of its own colour at the top left, its name
  // under it, on the same left edge.
  for (int i = 0; i < count; i++) {
    Spot s = cell(i);
    s.y += int((1 - arrived(now, 2 + i)) * 10);
    bool down = held && inside(t, cell(i));
    uint16_t colour = tint(small[i], kept, accent), bg = down ? CARD_DOWN : CARD;
    c.fillSmoothRoundRect(s.x, s.y, s.w, s.h, 18, bg);
    c.fillSmoothCircle(s.x + 24, s.y + 22, 14, colour);
    icon(c, small[i], s.x + 24, s.y + 22, 0.52f, TEXT, colour, kept);
    c.setFont(&fonts::FreeSans9pt7b);
    c.setTextSize(0.8f);
    String name = Look::fit(c, label(small[i], kept), s.w - 20);
    c.setTextSize(1);
    Look::text(c, name, s.x + 11, s.y + 49, &fonts::FreeSans9pt7b, TEXT, textdatum_t::middle_left, 0.8f);
  }
  // About to close by itself: a bar along the bottom, running out.
  float left = IDLE_CLOSE - (now - touchedAt);
  if (left < WARN) {
    int w = int(300 * constrain(left / WARN, 0.0f, 1.0f));
    c.fillSmoothRoundRect(10, 236, 300, 3, 1, CARD);
    if (w > 2) c.fillSmoothRoundRect(10, 236, w, 3, 1, DIM);
  }
  return pick;
}
}  // namespace Menu
