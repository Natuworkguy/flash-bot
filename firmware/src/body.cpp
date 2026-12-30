#include "body.h"

#include <M5Unified.h>

namespace {
constexpr uint32_t kBodyHz = 100000;
// The head's touch chip.
constexpr uint8_t kBodyTouch = 0x68, kBodySens = 0x02, kBodyCtrl1 = 0x08, kBodyCtrl2 = 0x09, kBodyRefRst1 = 0x0A, kBodyRefRst2 = 0x0B,
                  kBodyChHold1 = 0x0C, kBodyChHold2 = 0x0D, kBodyCalHold1 = 0x0E, kBodyCalHold2 = 0x0F, kBodyOutput1 = 0x10;
// The base's chip: its GPIO registers (pin 13 is the LEDs' data line) and its LED driver.
constexpr uint8_t kBodyGpioMH = 0x04, kBodyGpioPuH = 0x0A, kBodyGpioPdH = 0x0C, kBodyGpioDrvH = 0x14, kBodyLedCfg = 0x24,
                  kBodyLedRam = 0x30, kBodyLedPinBit = 13 - 8;
constexpr int kBodyLeds = 12;

uint8_t base = 0;
bool touchOk = false, lightsOk = false;

bool write8(uint8_t addr, uint8_t reg, uint8_t v) { return M5.In_I2C.writeRegister8(addr, reg, v, kBodyHz); }
uint8_t read8(uint8_t addr, uint8_t reg) { return M5.In_I2C.readRegister8(addr, reg, kBodyHz); }
void setPinBit(uint8_t reg, uint8_t b, bool on) {
  uint8_t v = read8(base, reg);
  write8(base, reg, on ? (v | (1 << b)) : (v & ~(1 << b)));
}

// --- Touch: which zones are touched, and the gesture they make --------------------------------
uint8_t zones[3];             // 0 front, 1 middle, 2 back: 0 none, 1..3 how firmly
uint32_t firstAt[3] = {0, 0, 0};
uint32_t downAt = 0, lastRead = 0;
bool down = false, gestured = false;

// --- Lights -----------------------------------------------------------------------------------
Body::Glow moodGlow = Body::Glow::Off, shownGlow = Body::Glow::Off;
uint32_t moodRgb = 0, shownRgb = 0;
float shownUntil = 0;  // 0: until set otherwise
bool shownSet = false, lightsLeft = false, touchLeft = false;
uint32_t eachRgb[kBodyLeds], nowRgb[kBodyLeds];
int bright = 60;
uint16_t sent[kBodyLeds];
bool sentOnce = false;
uint32_t lastSend = 0;

uint16_t to565(float r, float g, float b) {
  auto c = [](float v) { return (uint16_t)constrain(v, 0.0f, 255.0f); };
  return ((c(r) & 0xF8) << 8) | ((c(g) & 0xFC) << 3) | (c(b) >> 3);
}

// Where LED I is round its head, 0..1: the left row front to back, then the right back to front, so
// a spin goes round.
float around(int i) { return i < 6 ? i / 12.0f : (6 + (11 - i)) / 12.0f; }
}  // namespace

namespace Body {

void begin(uint8_t expander) {
  base = expander;
  // The touch panel: every channel on and calibrating, auto mode, its usual sensitivity.
  if (M5.In_I2C.start(kBodyTouch, false, kBodyHz) && M5.In_I2C.stop()) {
    touchOk = write8(kBodyTouch, kBodyRefRst1, 0x00) && write8(kBodyTouch, kBodyRefRst2, 0x00) && write8(kBodyTouch, kBodyChHold1, 0x00) &&
              write8(kBodyTouch, kBodyChHold2, 0x00) && write8(kBodyTouch, kBodyCalHold1, 0x00) && write8(kBodyTouch, kBodyCalHold2, 0x00);
    write8(kBodyTouch, kBodyCtrl2, 0x0F);  // reset
    write8(kBodyTouch, kBodyCtrl2, 0x07);
    write8(kBodyTouch, kBodyCtrl1, 0x22);
    for (uint8_t r = kBodySens; r < kBodySens + 5; r++) write8(kBodyTouch, r, 0x33);
  }
  // The lights: pin 13 an output, pulled up, push-pull; twelve of them.
  if (base) {
    setPinBit(kBodyGpioMH, kBodyLedPinBit, true);
    setPinBit(kBodyGpioPdH, kBodyLedPinBit, false);
    setPinBit(kBodyGpioPuH, kBodyLedPinBit, true);
    setPinBit(kBodyGpioDrvH, kBodyLedPinBit, false);
    lightsOk = write8(base, kBodyLedCfg, kBodyLeds);
  }
}

bool hasTouch() { return touchOk; }
bool hasLights() { return lightsOk; }
bool touching() { return down; }
int zone(int which) { return zones[constrain(which, 0, 2)]; }
void leaveLights(bool on) { lightsLeft = on, sentOnce = false; }
void leaveTouch(bool on) { touchLeft = on; }

Touch touch() {
  if (!touchOk || touchLeft || millis() - lastRead < 40) return Touch::None;
  lastRead = millis();
  uint8_t out = read8(kBodyTouch, kBodyOutput1);
  // Two bits a zone, back first in the chip's order: front, middle, back here.
  for (int j = 0; j < 3; j++) zones[2 - j] = (out >> (j * 2)) & 0x03;
  bool any = zones[0] || zones[1] || zones[2];
  uint32_t now = millis();
  for (int i = 0; i < 3; i++)
    if (zones[i] && !firstAt[i]) firstAt[i] = now;
  if (any && !down) {
    down = true;
    downAt = now;
    gestured = false;
  }
  if (any && down && !gestured && firstAt[0] && firstAt[1] && firstAt[2]) {
    // All three touched, one after another: a stroke, front to back or back to front.
    int32_t a = firstAt[1] - firstAt[0], b = firstAt[2] - firstAt[1];
    if (a > 30 && b > 30 && a < 500 && b < 500) {
      gestured = true;
      return Touch::StrokeForward;
    }
    if (-a > 30 && -b > 30 && -a < 500 && -b < 500) {
      gestured = true;
      return Touch::StrokeBack;
    }
  }
  if (any && down && !gestured && now - downAt > 1200) {
    gestured = true;
    return Touch::Hold;
  }
  if (!any && down) {
    down = false;
    for (auto& f : firstAt) f = 0;
    if (!gestured && now - downAt < 600) return Touch::Tap;
  }
  return Touch::None;
}

// The animations' own clock: running at the shown lights' speed, so changing it never jumps.
static float shownSpeed = 1, phase = 0, lastTick = 0;

void show(Glow glow, uint32_t rgb, float seconds, float speed) {
  shownSpeed = constrain(speed, .1f, 4.0f);
  shownGlow = glow;
  shownRgb = rgb;
  shownSet = glow != Glow::Off || seconds > 0;
  shownUntil = seconds > 0 ? millis() / 1000.0f + seconds : 0;
}

void showEach(const uint32_t colours[12], float seconds) {
  memcpy(eachRgb, colours, sizeof eachRgb);
  show(Glow::Each, 0, seconds);
}

void showing(uint32_t out[12]) { memcpy(out, nowRgb, sizeof nowRgb); }

bool sendRaw(const uint16_t rgb565[12]) {
  uint8_t data[kBodyLeds * 2];
  for (int i = 0; i < kBodyLeds; i++) data[i * 2] = rgb565[i] & 0xFF, data[i * 2 + 1] = rgb565[i] >> 8;
  if (!lightsOk || !M5.In_I2C.writeRegister(base, kBodyLedRam, data, sizeof data, kBodyHz)) return false;
  return write8(base, kBodyLedCfg, read8(base, kBodyLedCfg) | (1 << 6));  // show them
}

void mood(Glow glow, uint32_t rgb) {
  moodGlow = glow;
  moodRgb = rgb;
}

void brightness(int percent) { bright = constrain(percent, 0, 100); }

static float filled = 0;
void progress(float fraction) { filled = constrain(fraction, 0.0f, 1.0f); }

void tick(float now) {
  if (!lightsOk || lightsLeft) return;
  if (shownSet && shownUntil && now >= shownUntil) shownSet = false;
  phase += constrain(now - lastTick, 0.0f, .25f) * (shownSet ? shownSpeed : 1);
  lastTick = now;
  Glow glow = shownSet ? shownGlow : moodGlow;
  uint32_t rgb = shownSet ? shownRgb : moodRgb;
  float r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF, k = bright / 100.0f;
  // Its mood's own lights are a glow in the background, not a lamp: working (spinning) and
  // listening most of all, as they last longest. What Flash or a card asks for is shown in full.
  if (!shownSet) {
    k *= glow == Glow::Spin ? .3f : glow == Glow::Breathe ? .45f : glow == Glow::Solid ? .4f : glow == Glow::Progress ? .55f
       : glow == Glow::Sweep ? .6f : 1.0f;
  }
  uint16_t want[kBodyLeds];
  for (int i = 0; i < kBodyLeds; i++) {
    float level = 1, rr = r, gg = g, bb = b;
    float at = around(i);
    switch (glow) {
      case Glow::Off: level = 0; break;
      case Glow::Solid: break;
      case Glow::Each: rr = (eachRgb[i] >> 16) & 0xFF, gg = (eachRgb[i] >> 8) & 0xFF, bb = eachRgb[i] & 0xFF; break;
      case Glow::Breathe: level = .25f + .75f * (.5f + .5f * sinf(phase * 2.4f)); break;
      case Glow::Spin: {
        float d = fmodf(at - phase * .9f + 10, 1);
        level = powf(1 - d, 3);
        break;
      }
      case Glow::Flash: level = fmodf(phase * 3, 1) < .5f ? 1 : 0; break;
      case Glow::Progress: {  // a bar along each row, front to back; the one it's in fades as it empties
        float pos = (i < 6 ? i : 11 - i), lit = constrain(filled * 6 - pos, 0.0f, 1.0f);
        level = lit > 0 ? .12f + .88f * lit : 0.04f;
        break;
      }
      case Glow::Sweep: {  // a soft wave front to back, as when it's stroked
        float pos = (i < 6 ? i : 11 - i) / 5.0f, d = fabsf(pos - fmodf(phase * 1.2f, 1.6f) + .3f);
        level = .15f + .85f * fmaxf(0, 1 - d * 2.5f);
        break;
      }
      case Glow::Rainbow: {
        float h = fmodf(at + phase * .15f, 1) * 6;
        int s = (int)h;
        float f = h - s, q = 1 - f;
        float rgbs[6][3] = {{1, f, 0}, {q, 1, 0}, {0, 1, f}, {0, q, 1}, {f, 0, 1}, {1, 0, q}};
        rr = rgbs[s % 6][0] * 255, gg = rgbs[s % 6][1] * 255, bb = rgbs[s % 6][2] * 255;
        break;
      }
    }
    nowRgb[i] = (uint32_t(constrain(rr * level, 0.0f, 255.0f)) << 16) | (uint32_t(constrain(gg * level, 0.0f, 255.0f)) << 8) |
                uint32_t(constrain(bb * level, 0.0f, 255.0f));
    level *= k;
    want[i] = to565(rr * level, gg * level, bb * level);
  }
  // Only what changed, and no more than 30 times a second: the bus is the camera's and touch's too.
  if (sentOnce && !memcmp(want, sent, sizeof want)) return;
  if (millis() - lastSend < 33) return;
  lastSend = millis();
  if (!sendRaw(want)) return;
  memcpy(sent, want, sizeof want);
  sentOnce = true;
}
}  // namespace Body
