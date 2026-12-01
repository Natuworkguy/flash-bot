#include "battery.h"

#include <M5Unified.h>

namespace {
constexpr uint8_t kMonitor = 0x41;
constexpr uint32_t kMonitorHz = 100000;
constexpr uint8_t kShuntReg = 0x01, kBusReg = 0x02, kMakerReg = 0xFE;
constexpr float kShuntOhms = 0.01f, kShuntLsb = 2.5e-6f, kBusLsb = 1.25e-3f;
constexpr uint32_t kEvery = 2000;  // ms between reads

bool monitorOk = false;
int levelNow = -1;
bool chargingNow = false;
float ampsNow = -1, voltsNow = -1;
uint32_t readAt = 0;

bool read16(uint8_t reg, uint16_t& out) {
  uint8_t b[2];
  if (!M5.In_I2C.readRegister(kMonitor, reg, b, 2, kMonitorHz)) return false;
  out = b[0] << 8 | b[1];
  return true;
}

// Without its own reading, the level from the voltage of one lithium cell, roughly.
int levelFromVolts(float v) {
  static const float at[] = {3.3f, 3.6f, 3.7f, 3.8f, 3.9f, 4.0f, 4.1f, 4.2f};
  static const int pct[] = {0, 10, 25, 45, 60, 75, 90, 100};
  if (v <= at[0]) return 0;
  for (int i = 1; i < 8; i++)
    if (v <= at[i]) return pct[i - 1] + (pct[i] - pct[i - 1]) * (v - at[i - 1]) / (at[i] - at[i - 1]);
  return 100;
}
}  // namespace

namespace Battery {

void begin() {
  uint16_t maker = 0;
  monitorOk = read16(kMakerReg, maker) && maker == 0x5449;  // "TI"
  readAt = 0;
  tick();
}

void tick() {
  if (readAt && millis() - readAt < kEvery) return;
  readAt = millis() | 1;
  levelNow = M5.Power.getBatteryLevel();
  chargingNow = M5.Power.isCharging() == m5::Power_Class::is_charging;
  if (monitorOk) {
    uint16_t shunt, bus;
    if (read16(kShuntReg, shunt) && read16(kBusReg, bus)) {
      float amps = fabsf(int16_t(shunt) * kShuntLsb / kShuntOhms);
      ampsNow = ampsNow < 0 ? amps : ampsNow * .6f + amps * .4f;
      voltsNow = bus * kBusLsb;
    }
  }
  if ((levelNow < 0 || levelNow > 100) && voltsNow > 2.5f && voltsNow < 4.5f) levelNow = levelFromVolts(voltsNow);
  if (levelNow > 100) levelNow = -1;
}

int level() { return levelNow; }
bool charging() { return chargingNow; }
float amps() { return ampsNow; }
float volts() { return voltsNow; }
bool hasMonitor() { return monitorOk; }
}  // namespace Battery
