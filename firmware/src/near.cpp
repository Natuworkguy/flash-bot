#include "near.h"

#include <M5Unified.h>

namespace {
constexpr uint8_t AT = 0x23, ALS = 0x80, CLOSE = 0x81, LED = 0x82, PULSES = 0x83, PS_RATE = 0x84, ALS_RATE = 0x85,
                  PART = 0x86, DATA = 0x88, PS_DATA = 0x8D;
constexpr uint32_t HZ = 400000, STAYS_MS = 5000;
int here = -1;  // -1 not looked for yet, 0 none, 1 there
bool on = false;
uint32_t wantedAt = 0, readAt = 0;
int nearNow = -1;
float luxNow = -1;

bool put(uint8_t reg, uint8_t v) { return M5.In_I2C.writeRegister8(AT, reg, v, HZ); }
}  // namespace

namespace Near {
void tick(bool want) {
  uint32_t t = millis();
  if (want) wantedAt = t | 1;
  bool stay = wantedAt && t - wantedAt < STAYS_MS;
  if (here == 0 || (!stay && !on)) return;
  if (here < 0) here = M5.In_I2C.readRegister8(AT, PART, HZ) == 0x92;
  if (!here) return;
  if (stay != on) {
    on = stay;
    if (on) {
      put(LED, 0x7F);      // 60 kHz, 100 mA
      put(PULSES, 0x08);
      put(PS_RATE, 0x02);  // every 100 ms
      put(ALS_RATE, 0x01);
      put(CLOSE, 0x03);
      put(ALS, 0x01);
    } else {
      put(CLOSE, 0x00);
      put(ALS, 0x00);
      nearNow = -1;
      luxNow = -1;
    }
    readAt = t;
    return;
  }
  if (t - readAt < 100) return;
  readAt = t;
  uint8_t d[4];
  if (M5.In_I2C.readRegister(AT, PS_DATA, d, 2, HZ)) {
    int raw = (d[0] | (d[1] & 0x07) << 8);  // 0 to 2047, much steeper close by
    nearNow = constrain(int(100 * sqrtf(raw / 2047.0f)), 0, 100);
  }
  if (M5.In_I2C.readRegister(AT, DATA, d, 4, HZ)) {
    // Its two channels, visible with infrared and infrared alone, by its datasheet's sums.
    float ir = d[0] | d[1] << 8, all = d[2] | d[3] << 8, ratio = all + ir > 0 ? ir / (all + ir) : 1;
    float v = ratio < .45f ? 1.7743f * all + 1.1059f * ir : ratio < .64f ? 4.2785f * all - 1.9548f * ir
              : ratio < .85f ? .5926f * all + .1185f * ir : 0;
    luxNow = fmaxf(0, v);
  }
}
int near() { return nearNow; }
float lux() { return luxNow; }
}  // namespace Near
