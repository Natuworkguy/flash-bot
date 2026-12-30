#include "screen.h"

#include <Preferences.h>
#include <math.h>

namespace {
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
constexpr uint16_t GREY = rgb(0x14, 0x14, 0x13);
constexpr int SUB = 4;  // rows looked at in each pixel, for a soft curve

void (*lastTouch_)(M5Canvas&) = nullptr;
bool left_ = false;
volatile int radius_ = 0;
volatile bool black_ = false;
// For the corner now set: how much of each pixel of one corner (RADIUS x RADIUS, top left) is
// inside the rounded screen, 0 (black) to 255 (as drawn).
uint8_t cover_[Screen::MOST_ROUND * Screen::MOST_ROUND];
int coverFor_ = -1;

void work(int r) {
  for (int y = 0; y < r; y++) {
    float sum[Screen::MOST_ROUND] = {0};
    for (int s = 0; s < SUB; s++) {
      float dy = r - (y + (s + 0.5f) / SUB);
      float edge = r - sqrtf(fmaxf(0, (float)r * r - dy * dy));  // where the inside starts on this row
      for (int x = 0; x < r; x++) sum[x] += constrain(x + 1 - edge, 0.0f, 1.0f);
    }
    for (int x = 0; x < r; x++) cover_[y * r + x] = (uint8_t)lroundf(sum[x] / SUB * 255);
  }
  coverFor_ = r;
}

void keep(const char* key, int value) {
  Preferences saved;
  if (!saved.begin("screen", false)) return;
  if (saved.getInt(key, -1) != value) saved.putInt(key, value);
  saved.end();
}

// The pixel at X, Y, COVER/255 of it kept and the rest black.
void dim(M5Canvas& c, int x, int y, uint8_t cover) {
  if (cover == 255) return;
  if (cover == 0) {
    c.drawPixel(x, y, 0);
    return;
  }
  auto p = c.readPixelRGB(x, y);
  c.drawPixel(x, y, c.color565(p.R8() * cover / 255, p.G8() * cover / 255, p.B8() * cover / 255));
}
}  // namespace

namespace Screen {

void begin() {
  Preferences saved;
  if (!saved.begin("screen", true)) return;
  radius_ = constrain(saved.getInt("corners", 0), 0, MOST_ROUND);
  black_ = saved.getInt("black", 0) == 1;
  saved.end();
}

void corners(int radius) {
  radius = constrain(radius, 0, MOST_ROUND);
  radius_ = radius;
  keep("corners", radius);
}

void black(bool on) {
  black_ = on;
  keep("black", on ? 1 : 0);
}

int corners() { return radius_; }
bool black() { return black_; }
uint16_t bg() { return black_ ? 0 : GREY; }

void lastTouch(void (*with)(M5Canvas& canvas)) { lastTouch_ = with; }

void leave(bool on) { left_ = on; }

void present(M5Canvas& c) {
  if (left_) return;
  if (lastTouch_) lastTouch_(c);
  int r = radius_;
  int w = c.width(), h = c.height();
  r = min(r, min(w, h) / 2);
  if (r > 0) {
    if (coverFor_ != r) work(r);  // only ever drawn from its main loop
    for (int y = 0; y < r; y++) {
      // The pixels wholly outside, in one stroke a row at each corner, then the soft ones by the curve.
      int out = 0;
      while (out < r && cover_[y * r + out] == 0) out++;
      if (out) {
        c.drawFastHLine(0, y, out, 0);
        c.drawFastHLine(w - out, y, out, 0);
        c.drawFastHLine(0, h - 1 - y, out, 0);
        c.drawFastHLine(w - out, h - 1 - y, out, 0);
      }
      for (int x = out; x < r; x++) {
        uint8_t k = cover_[y * r + x];
        if (k == 255) break;
        dim(c, x, y, k);
        dim(c, w - 1 - x, y, k);
        dim(c, x, h - 1 - y, k);
        dim(c, w - 1 - x, h - 1 - y, k);
      }
    }
  }
  c.pushSprite(0, 0);
}

}  // namespace Screen
