#include "look.h"

namespace Look {

void text(M5Canvas& c, const String& s, int x, int y, const lgfx::IFont* font, uint16_t colour, textdatum_t datum,
          float size) {
  c.setFont(font);
  c.setTextSize(size);
  c.setTextDatum(datum);
  c.setTextColor(colour);
  c.drawString(s, x, y);
  c.setTextSize(1);
}

String fit(M5Canvas& c, const String& s, int width) {
  if (c.textWidth(s) <= width) return s;
  String cut = s;
  while (cut.length() > 1 && c.textWidth(cut + "...") > width) cut.remove(cut.length() - 1);
  return cut + "...";
}

int words(M5Canvas& c, const String& s, int x, int y, int width, uint16_t colour, int most, int lineH,
          textdatum_t datum) {
  c.setFont(&fonts::FreeSans9pt7b);
  c.setTextDatum(datum);
  c.setTextColor(colour);
  String line, word;
  int lines = 0;
  auto flush = [&](bool last) {
    if (lines >= most) return;
    String shown = line;
    if (lines == most - 1 && !last) shown = fit(c, line + " ...", width);
    c.drawString(shown, x, y + lines * lineH);
    lines++;
    line = "";
  };
  for (size_t i = 0; i <= s.length(); i++) {
    char ch = i < s.length() ? s[i] : ' ';
    if (ch != ' ') {
      word += ch;
      continue;
    }
    if (!word.length()) continue;
    String next = line.length() ? line + " " + word : word;
    if (c.textWidth(next) > width && line.length()) {
      flush(false);
      next = word;
    }
    line = next;
    word = "";
  }
  if (line.length()) flush(true);
  return y + (lines ? lines - 1 : 0) * lineH;
}

void title(M5Canvas& c, const String& s, uint16_t accent, bool hasBack, int y) {
  int x = hasBack ? 54 : EDGE;
  c.fillSmoothRoundRect(x, y - 10, 4, 20, 2, accent);
  c.setFont(&fonts::FreeSansBold12pt7b);
  text(c, fit(c, s, W - x - 12 - EDGE), x + 12, y + 1, &fonts::FreeSansBold12pt7b, TEXT);
}

void back(M5Canvas& c, bool pressed) {
  c.fillSmoothCircle(30, 22, 16, pressed ? PRESSED : RAISED_2);
  c.drawWideLine(33, 15, 26, 22, 2.6f, TEXT);
  c.drawWideLine(26, 22, 33, 29, 2.6f, TEXT);
}

bool backHit(int x, int y) { return x < 54 && y < 46; }

int pillWidth(M5Canvas& c, const String& label) {
  c.setFont(&fonts::FreeSansBold9pt7b);
  return c.textWidth(label) + 36;
}

void pill(M5Canvas& c, const String& label, int x, int y, int w, uint16_t accent, bool primary, bool pressed, bool off,
          int h) {
  uint16_t fill = off ? RAISED : primary ? accent : RAISED_2;
  if (pressed) fill = primary ? PRESSED : PRESSED;
  c.fillSmoothRoundRect(x, y, w, h, h / 2, fill);
  uint16_t ink = off ? DIM : (primary && !pressed) ? BG : TEXT;
  text(c, label, x + w / 2, y + h / 2 + 1, &fonts::FreeSansBold9pt7b, ink, textdatum_t::middle_center);
}

void group(M5Canvas& c, int x, int y, int w, int rows, int rowH) {
  if (rows <= 0) return;
  c.fillSmoothRoundRect(x, y, w, rows * rowH, 14, RAISED);
  for (int i = 1; i < rows; i++) c.drawFastHLine(x + 16, y + i * rowH, w - 16, LINE);
}

void wifiGlyph(M5Canvas& c, int x, int y, bool online) {
  // three arcs over a dot, fanning up from (x, y)
  uint16_t ink = online ? TEXT : DIM;
  c.fillSmoothCircle(x, y, 2, ink);
  for (int i = 1; i <= 2; i++) c.fillArc(x, y, 4 + i * 4, 2.5f + i * 4, 225, 315, ink);
  if (!online) c.drawWideLine(x - 8, y - 11, x + 8, y + 2, 1.8f, BAD);
}

void batteryGlyph(M5Canvas& c, int x, int y, int percent, bool charging) {
  // x, y: its left middle
  uint16_t fill = charging ? GOOD : percent <= 15 ? BAD : TEXT;
  c.drawRoundRect(x, y - 6, 24, 12, 3, SUB);
  c.fillSmoothRoundRect(x + 25, y - 2, 2, 4, 1, SUB);
  int w = max(2, 20 * constrain(percent, 0, 100) / 100);
  c.fillSmoothRoundRect(x + 2, y - 4, w, 8, 1, fill);
}

void status(M5Canvas& c, const String& time, int battery, bool charging, bool online) {
  // the time on the left; the Wi-Fi, percent and battery to the right, ending at 262 (the close
  // button's room is after that)
  text(c, time.length() ? time : String("Flash Bot"), EDGE + 2, 20, &fonts::FreeSansBold9pt7b, TEXT);
  int x = 236;  // the battery's left edge
  int left = x;
  if (battery >= 0) {
    batteryGlyph(c, x, 20, battery, charging);
    String pct = String(battery) + "%";
    c.setFont(&fonts::FreeSans9pt7b);
    c.setTextSize(0.85f);
    int tw = c.textWidth(pct);
    c.setTextSize(1);
    text(c, pct, x - 6, 21, &fonts::FreeSans9pt7b, SUB, textdatum_t::middle_right, 0.85f);
    left = x - 6 - tw;
  }
  wifiGlyph(c, left - 18, 26, online);
}

void spinner(M5Canvas& c, int cx, int cy, float now, uint16_t colour, float r) {
  int lead = int(now * 12) % 12;
  for (int i = 0; i < 12; i++) {
    float a = i * 0.5236f - 1.5708f;
    int age = (lead - i + 12) % 12;
    uint16_t ink = age == 0 ? colour : age < 4 ? SUB : DIM;
    c.drawWideLine(cx + cosf(a) * r * 0.5f, cy + sinf(a) * r * 0.5f, cx + cosf(a) * r, cy + sinf(a) * r, r * 0.17f,
                   ink);
  }
}
}  // namespace Look
