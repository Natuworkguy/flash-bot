// Flash Bot's look, shared by its screens: one set of colours, a large title on the left with a short
// bar of its eye colour beside it, grouped lists, pill buttons that line up with the words, a status
// line, and a spinner for the waits. Every block keeps a gap from the next; nothing touches.
#pragma once
#include <M5Unified.h>

namespace Look {
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }

// Black, then two raised surfaces, the lines between rows, and the words.
constexpr uint16_t BG = rgb(0x00, 0x00, 0x00);
constexpr uint16_t RAISED = rgb(0x1c, 0x1c, 0x1e);
constexpr uint16_t RAISED_2 = rgb(0x2c, 0x2c, 0x2e);
constexpr uint16_t PRESSED = rgb(0x3a, 0x3a, 0x3c);
constexpr uint16_t LINE = rgb(0x38, 0x38, 0x3a);
constexpr uint16_t TEXT = rgb(0xff, 0xff, 0xff);
constexpr uint16_t SUB = rgb(0x8e, 0x8e, 0x93);
constexpr uint16_t DIM = rgb(0x48, 0x48, 0x4a);
constexpr uint16_t GOOD = rgb(0x30, 0xd1, 0x58);
constexpr uint16_t BAD = rgb(0xff, 0x45, 0x3a);
constexpr uint16_t WARM = rgb(0xff, 0x9f, 0x0a);

constexpr int W = 320, H = 240;
constexpr int EDGE = 14;     // the left margin every title, list and button lines up on
constexpr int GAP = 8;       // between blocks
constexpr int ROUND = 18;    // a card's corners
constexpr int PILL_H = 34;

void text(M5Canvas& c, const String& s, int x, int y, const lgfx::IFont* font, uint16_t colour,
          textdatum_t datum = textdatum_t::middle_left, float size = 1);
// Words over lines no wider than WIDTH, from Y down, LINE_H apart, at most MOST lines; where the last
// one ends (its y).
int words(M5Canvas& c, const String& s, int x, int y, int width, uint16_t colour, int most = 4, int lineH = 19,
          textdatum_t datum = textdatum_t::middle_left);
// S cut to WIDTH with "..." in the font now set.
String fit(M5Canvas& c, const String& s, int width);

// The large title, on the left, with its eye-colour bar; BACK leaves room for the back button.
void title(M5Canvas& c, const String& s, uint16_t accent, bool back = false, int y = 22);
// The round back button, top left.
void back(M5Canvas& c, bool pressed = false);
bool backHit(int x, int y);

// A pill button. PRIMARY fills it with ACCENT; OFF greys it out.
void pill(M5Canvas& c, const String& label, int x, int y, int w, uint16_t accent, bool primary = false,
          bool pressed = false, bool off = false, int h = PILL_H);
// The width a pill needs for LABEL.
int pillWidth(M5Canvas& c, const String& label);

// A grouped list's card, ROWS rows ROW_H tall, with a line between each.
void group(M5Canvas& c, int x, int y, int w, int rows, int rowH);

// The status line: TIME (or "Flash Bot"), whether it reaches Flash, and its battery.
void status(M5Canvas& c, const String& time, int battery, bool charging, bool online);
void wifiGlyph(M5Canvas& c, int x, int y, bool online);
void batteryGlyph(M5Canvas& c, int x, int y, int percent, bool charging);

// A spinner of twelve fading spokes, turning with NOW (seconds).
void spinner(M5Canvas& c, int cx, int cy, float now, uint16_t colour, float r = 12);
}  // namespace Look
