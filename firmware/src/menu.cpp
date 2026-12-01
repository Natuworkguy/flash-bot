#include "menu.h"

namespace {
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
const uint16_t BG = rgb(0x12, 0x12, 0x11), CARD = rgb(0x2a, 0x2a, 0x28), CARD_DOWN = rgb(0x3d, 0x3d, 0x3a);
const uint16_t TEXT = rgb(0xf5, 0xf4, 0xef), SUB = rgb(0x9a, 0x97, 0x8f), DIM = rgb(0x5c, 0x5a, 0x55);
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

// The top line: the time, its battery and Wi-Fi, and the close button.
void header(M5Canvas& c) {
  text(c, clockText.length() ? clockText : String("Flash Bot"), 14, 20, &fonts::FreeSansBold12pt7b, TEXT, 0.92f, textdatum_t::middle_left);
  int x = 262;
  if (battery >= 0) {
    // the battery: its outline, filled as full as it is, green while charging, red when low
    uint16_t fill = charging ? rgb(0x62, 0xc0, 0x73) : battery <= 15 ? rgb(0xe5, 0x48, 0x4d) : TEXT;
    c.drawRoundRect(x - 24, 14, 22, 12, 3, SUB);
    c.fillRect(x - 2, 18, 2, 4, SUB);
    c.fillSmoothRoundRect(x - 22, 16, max(2, 18 * battery / 100), 8, 1, fill);
    text(c, String(battery) + "%", x - 30, 20, &fonts::FreeSans9pt7b, SUB, 0.85f, textdatum_t::middle_right);
  }
  if (!online) text(c, "Offline", 150, 20, &fonts::FreeSans9pt7b, rgb(0xe5, 0x6a, 0x4d), 0.85f);
  c.fillSmoothCircle(296, 20, 13, CARD);
  c.drawWideLine(291.5f, 15.5f, 300.5f, 24.5f, 2.4f, TEXT);
  c.drawWideLine(300.5f, 15.5f, 291.5f, 24.5f, 2.4f, TEXT);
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
  // Talk to me: filled in its eye colour, the bubble cut from it.
  {
    int dy = int((1 - arrived(now, 0)) * 10);
    bool down = held && inside(t, TALK);
    uint16_t fill = tint(Tile::Talk, kept, accent), bg = down ? CARD_DOWN : fill, fg = down ? fill : BG;
    c.fillSmoothRoundRect(TALK.x, TALK.y + dy, TALK.w, TALK.h, 16, bg);
    icon(c, Tile::Talk, TALK.x + 32, TALK.y + dy + 27, 0.9f, fg, bg, kept);
    text(c, label(Tile::Talk, kept), TALK.x + 58, TALK.y + dy + TALK.h / 2, &fonts::FreeSansBold12pt7b, fg, 0.82f,
         textdatum_t::middle_left);
  }
  // Sleep.
  {
    int dy = int((1 - arrived(now, 1)) * 10);
    bool down = held && inside(t, SLEEP);
    uint16_t bg = down ? CARD_DOWN : CARD, colour = tint(Tile::Sleep, kept, accent);
    c.fillSmoothRoundRect(SLEEP.x, SLEEP.y + dy, SLEEP.w, SLEEP.h, 16, bg);
    icon(c, Tile::Sleep, SLEEP.x + 30, SLEEP.y + dy + 29, 0.85f, colour, bg, kept);
    text(c, "z", SLEEP.x + 42, SLEEP.y + dy + 16, &fonts::FreeSansBold9pt7b, colour, 0.8f);
    text(c, label(Tile::Sleep, kept), SLEEP.x + 56, SLEEP.y + dy + SLEEP.h / 2, &fonts::FreeSansBold12pt7b, TEXT, 0.82f,
         textdatum_t::middle_left);
  }
  // The rest: each its icon on a circle of its own colour, its name under it.
  for (int i = 0; i < count; i++) {
    Spot s = cell(i);
    s.y += int((1 - arrived(now, 2 + i)) * 10);
    bool down = held && inside(t, cell(i));
    uint16_t colour = tint(small[i], kept, accent), bg = down ? CARD_DOWN : CARD;
    c.fillSmoothRoundRect(s.x, s.y, s.w, s.h, 14, bg);
    c.fillSmoothCircle(s.x + s.w / 2, s.y + 23, 16, colour);
    icon(c, small[i], s.x + s.w / 2, s.y + 23, 0.62f, TEXT, colour, kept);
    text(c, label(small[i], kept), s.x + s.w / 2, s.y + 51, &fonts::FreeSans9pt7b, TEXT, 0.88f);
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
